#include "editor/editor.h"
#include "render/gl_device.h"

#include <ImGuizmo.h>

#ifdef _WIN32
#include <process.h>
#else
#include <spawn.h>
#endif

#ifndef _WIN32
extern char** environ;
#endif

namespace rune::editor {
    Editor::Editor(SDL_Window* target, const Options& settings, const std::filesystem::path& gameExecutable)
        : window(target)
        , options(settings)
        , gamePath(gameExecutable)
    {
        orthoViews[0] = { "Top", 0, 1, 1.0f };
        orthoViews[1] = { "Front", 0, 2, -1.0f };
        orthoViews[2] = { "Side", 1, 2, -1.0f };
        for (size_t i = 0; i < panes.size(); i++) {
            panes[i].kind = static_cast<rune::editorviews::PaneKind>(i);
        }
    }

    Editor::~Editor()
    {
        releasePanes();
        releaseFramebuffer();
        if (audioReady) {
            rune::audio::shutdown();
        }
    }

    void Editor::start()
    {
        ImGuizmo::GetStyle().Colors[ImGuizmo::TEXT] = ImVec4(0, 0, 0, 0);
        ImGuizmo::GetStyle().Colors[ImGuizmo::TEXT_SHADOW] = ImVec4(0, 0, 0, 0);
        log.start();
        rune::objects::setEditorMode(true);
        std::filesystem::path gameRoot = rune::config::findGameRoot(RUNE_GAME_DATA);
        rune::engine::initialize(gameRoot.string());
        renderer = std::make_unique<rune::SceneRenderer>(std::make_unique<rune::GLRenderDevice>());
        for (const auto& entry : std::filesystem::directory_iterator(gameRoot / "Maps")) {
            if (entry.path().extension() == ".run") {
                mapNames.push_back(entry.path().stem().string());
            }
        }
        std::sort(mapNames.begin(), mapNames.end());
        for (const auto& entry : std::filesystem::directory_iterator(gameRoot / "Textures")) {
            if (lower(entry.path().extension().string()) == ".utx") {
                texturePackages.push_back(entry.path().stem().string());
            }
        }
        std::sort(texturePackages.begin(), texturePackages.end());
        buildClassTree();
        std::filesystem::path mapFile = options.map;
        if (!options.blankMap.empty()) {
            newMap(options.blankMap);
        } else if (mapFile.has_parent_path() && std::filesystem::is_regular_file(mapFile)) {
            openMapFile(mapFile);
        } else {
            openMap(options.map);
        }
        if (!options.select.empty()) {
            command("select " + options.select);
        }
        for (const auto& [frame, action] : options.actions) {
            scheduleAction(frame, action);
        }
    }

    bool Editor::openMapFile(const std::filesystem::path& file)
    {
        std::string name = file.stem().string();
        if (!rune::objects::loadPackageFile(rune::Name(name), file, false)) {
            status = "cannot open " + file.string();
            return false;
        }
        if (!openMap(name)) {
            return false;
        }
        currentFile = file;
        return true;
    }

    bool Editor::openMap(const std::string& mapName)
    {
        rune::Linker* linker = rune::objects::loadPackage(rune::Name(mapName));
        if (!linker) {
            status = "map not found: " + mapName;
            std::fprintf(stderr, "%s\n", status.c_str());
            return false;
        }
        int32_t ref = linker->findExport(rune::Name("MyLevel"), rune::Name("Level"), "*");
        rune::ULevel* newLevel = rune::cast<rune::ULevel>(linker->object(ref));
        if (!newLevel) {
            status = "no level in " + mapName;
            std::fprintf(stderr, "%s\n", status.c_str());
            return false;
        }
        return useLevel(newLevel, mapName);
    }

    bool Editor::useLevel(rune::ULevel* newLevel, const std::string& mapName)
    {
        renderer->flushLevel();
        if (level && level != newLevel) {
            rune::objects::unloadPackage(level->outermost()->name);
        }
        level = newLevel;
        currentMap = mapName;
        currentFile.clear();
        selected = nullptr;
        selectedActors.clear();
        contextActor = nullptr;
        selectedSurfs.clear();
        history.clear();
        savedRegions.clear();
        rune::objects::ensureLoaded(level);
        rune::objects::flushLoads();
        for (rune::UObject* actor : level->actors) {
            if (actor) {
                rune::objects::ensureLoaded(actor);
            }
        }
        rune::objects::flushLoads();
        for (rune::UObject* actor : level->actors) {
            if (actor && actor->data && actor->isA(rune::Name("Actor"))) {
                std::array<uint8_t, sizeof(rune::PointRegion)> region {};
                std::memcpy(region.data(), rune::actor::Region(actor), sizeof(rune::PointRegion));
                savedRegions.emplace(actor, region);
                *reinterpret_cast<rune::UObject**>(rune::actor::Region(actor)) = nullptr;
            }
        }
        refreshActors();
        rune::objects::ensureLoaded(level->model);
        rune::objects::flushLoads();
        buildEdges();
        brushCache.clear();
        placeCamera();
        status = "opened " + mapName;
        return true;
    }

    void Editor::refreshActors()
    {
        actors.clear();
        for (rune::UObject* actor : level->actors) {
            if (actor && !actor->destroyed && actor->data && actor->isA(rune::Name("Actor"))) {
                actors.push_back(actor);
            }
        }
        if (selected && (selected->destroyed || std::find(actors.begin(), actors.end(), selected) == actors.end())) {
            selected = nullptr;
        }
        std::erase_if(selectedActors, [&](rune::UObject* actor) {
            return actor->destroyed || std::find(actors.begin(), actors.end(), actor) == actors.end();
        });
    }

    void Editor::placeCamera()
    {
        cameraLocation = {};
        cameraRotation = {};
        for (rune::UObject* actor : actors) {
            if (actor->isA(rune::Name("PlayerStart"))) {
                cameraLocation = rune::actor::Location(actor) + rune::Vector { 0, 0, 40 };
                cameraRotation = rune::actor::Rotation(actor);
                cameraRotation.roll = 0;
                break;
            }
        }
        for (OrthoView& view : orthoViews) {
            view.centerH = component(cameraLocation, view.horizontal);
            view.centerV = component(cameraLocation, view.vertical);
            view.zoom = 0.08f;
        }
        syncPanes();
    }

    void Editor::focusSelected()
    {
        if (!selected) {
            return;
        }
        rune::Vector target = rune::actor::Location(selected);
        cameraLocation = target - rune::rotationVector(cameraRotation) * 256.0f;
        for (OrthoView& view : orthoViews) {
            view.centerH = component(target, view.horizontal);
            view.centerV = component(target, view.vertical);
        }
        syncPanes();
    }

    void Editor::select(rune::UObject* actor)
    {
        if (selected != actor) {
            editingKey = nullptr;
            componentSelection.clear();
        }
        selected = actor;
        selectedActors.clear();
        if (actor) {
            selectedActors.insert(actor);
        }
        selectionChanged = true;
    }

    void Editor::buildClassTree()
    {
        classChildren.clear();
        for (rune::UObject* object : rune::objects::all()) {
            rune::UClass* cls = rune::cast<rune::UClass>(object);
            if (!cls || object->destroyed) {
                continue;
            }
            rune::UClass* parent = cls->superClass();
            if (parent) {
                classChildren[parent].push_back(cls);
            }
        }
        for (auto& entry : classChildren) {
            std::sort(entry.second.begin(), entry.second.end(), [](rune::UClass* a, rune::UClass* b) {
                return a->name.str() < b->name.str();
            });
        }
        actorClass = rune::objects::findClass("Engine.Actor");
    }

    void Editor::menuBar()
    {
        if (!ImGui::BeginMainMenuBar()) {
            return;
        }
        if (ImGui::BeginMenu(withIcon(icons::File, "File").c_str())) {
            if (ImGui::BeginMenu(withIcon(icons::Open, "Open Map").c_str())) {
                for (const std::string& mapName : mapNames) {
                    if (ImGui::MenuItem(mapName.c_str(), nullptr, mapName == currentMap)) {
                        pendingCommand = "open " + mapName;
                    }
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu(withIcon(icons::Open, "Open User Map").c_str())) {
                std::error_code error;
                if (std::filesystem::is_directory(userMapsDirectory(), error)) {
                    for (const auto& entry : std::filesystem::directory_iterator(userMapsDirectory(), error)) {
                        if (entry.path().extension() == ".run" && ImGui::MenuItem(entry.path().stem().string().c_str())) {
                            pendingCommand = "openfile " + entry.path().string();
                        }
                    }
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem(withIcon(icons::New, "New Map").c_str())) {
                pendingCommand = "new Untitled";
            }
            if (ImGui::MenuItem(withIcon(icons::Save, "Save").c_str(), "Ctrl+S")) {
                command("save");
            }
            if (ImGui::BeginMenu("Save As")) {
                ImGui::InputText("Name", saveName.data(), saveName.size());
                if (ImGui::Button("Save") && saveName[0]) {
                    command(std::string("saveas ") + saveName.data());
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndMenu();
            }
            contentPackagesMenu();
            t3dFileItems();
            if (ImGui::MenuItem(withIcon(icons::Play, "Play Map").c_str())) {
                command("play");
            }
            if (ImGui::MenuItem("Quit")) {
                running = false;
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(withIcon(icons::Edit, "Edit").c_str())) {
            std::string undoLabel = withIcon(icons::Undo, ("Undo " + history.nextUndo()).c_str());
            std::string redoLabel = withIcon(icons::Redo, ("Redo " + history.nextRedo()).c_str());
            if (ImGui::MenuItem(undoLabel.c_str(), "Ctrl+Z", false, history.undoCount() > 0)) {
                command("undo");
            }
            if (ImGui::MenuItem(redoLabel.c_str(), "Ctrl+Y", false, history.redoCount() > 0)) {
                command("redo");
            }
            if (ImGui::MenuItem(withIcon(icons::Duplicate, "Duplicate").c_str(), "Ctrl+D", false, selected != nullptr)) {
                command("duplicate");
            }
            if (ImGui::MenuItem(withIcon(icons::Delete, "Delete").c_str(), "Del", false, selected != nullptr)) {
                command("delete");
            }
            selectionEditItems();
            ImGui::Separator();
            if (ImGui::BeginMenu("Select Surfaces")) {
                surfaceSelectMenu();
                ImGui::EndMenu();
            }
            ImGui::Separator();
            ImGui::MenuItem(withIcon(icons::Search, "Search for Actors...").c_str(), "Ctrl+F", &showFind);
            if (ImGui::MenuItem("Find Next", "F3")) {
                findNext();
            }
            ImGui::EndMenu();
        }
        actorMenu();
        if (ImGui::BeginMenu(withIcon(icons::Build, "Build").c_str())) {
            if (ImGui::MenuItem("Rebuild Geometry")) {
                command("rebuild");
            }
            if (ImGui::MenuItem("Rebuild Lighting")) {
                command("light");
            }
            if (ImGui::MenuItem("Rebuild BSP")) {
                command("rebuildbsp");
            }
            if (ImGui::MenuItem("Define Paths")) {
                command("paths define");
            }
            if (ImGui::MenuItem("Rebuild All")) {
                command("rebuild");
                command("light");
                command("paths define");
            }
            if (ImGui::MenuItem("Rebuild Options...")) {
                showRebuild = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Validate Level")) {
                command("mapcheck");
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(withIcon(icons::View, "View").c_str())) {
            if (ImGui::MenuItem(withIcon(icons::Focus, "Focus selection").c_str(), nullptr, false, selected != nullptr)) {
                focusSelected();
            }
            if (ImGui::MenuItem(withIcon(icons::Camera, "Reset cameras").c_str())) {
                placeCamera();
            }
            ImGui::MenuItem("Surface mode", nullptr, &surfaceMode);
            ImGui::MenuItem(withIcon(icons::Grid, "Grid...").c_str(), nullptr, &showGrid);
            ImGui::MenuItem("Level Properties...", nullptr, &showLevelProperties);
            ImGui::Separator();
            ImGui::MenuItem("Show Links", nullptr, &showPaths);
            ImGui::MenuItem("Actor Icons", nullptr, &showActorIcons);
            selectionViewItems();
            if (ImGui::BeginMenu(withIcon(icons::Layout, "Layout").c_str())) {
                if (ImGui::MenuItem("2x2 Views", nullptr, maximizedPane < 0)) {
                    maximizedPane = -1;
                }
                const char* paneNames[4] = { "Maximize Top Left", "Maximize Top Right", "Maximize Bottom Left", "Maximize Bottom Right" };
                for (int i = 0; i < 4; i++) {
                    if (ImGui::MenuItem(paneNames[i], nullptr, maximizedPane == i)) {
                        maximizedPane = i;
                    }
                }
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(withIcon(icons::Script, "Script").c_str())) {
            ImGui::MenuItem("Script Editor", nullptr, &showScripts);
            if (ImGui::MenuItem("Compile Changed", "F7")) {
                pendingCommand = "compilescripts changed";
            }
            if (ImGui::MenuItem("Compile All")) {
                pendingCommand = "compilescripts all";
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Export Changed Scripts")) {
                pendingCommand = "exportscripts changed";
            }
            if (ImGui::MenuItem("Export All Scripts")) {
                pendingCommand = "exportscripts all";
            }
            if (ImGui::BeginMenu("Save Package")) {
                for (const std::string& packageName : scripts.scriptPackages()) {
                    if (ImGui::MenuItem(packageName.c_str())) {
                        pendingCommand = "savepackage " + packageName;
                    }
                }
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(withIcon(icons::Brush, "Brush").c_str())) {
            ImGui::InputText("File", brushFile.data(), brushFile.size());
            ImGui::Checkbox("Merge coplanars on import", &brushMerge);
            if (ImGui::Button("Import") && brushFile[0]) {
                command(std::string("brushimport ") + brushFile.data() + (brushMerge ? " 1" : " 0"));
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Export") && brushFile[0]) {
                command(std::string("brushexport ") + brushFile.data());
                ImGui::CloseCurrentPopup();
            }
            brushMenuItems();
            builderMenuItems();
            ImGui::EndMenu();
        }
        moverMenu();
        if (ImGui::BeginMenu(withIcon(icons::Tools, "Tools").c_str())) {
            ImGui::MenuItem(withIcon(icons::Log, "Log").c_str(), nullptr, &showLog);
            ImGui::MenuItem("Results", nullptr, &showResults);
            builderToolsMenuItems();
            ImGui::EndMenu();
        }
        std::string title = status + "   " + currentMap + "  " + std::to_string(actors.size()) + " actors";
        ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 16.0f, ImGui::GetWindowWidth() - ImGui::CalcTextSize(title.c_str()).x - 16.0f));
        ImGui::TextUnformatted(title.c_str());
        ImGui::EndMainMenuBar();
    }

    void Editor::frame(int width, int height)
    {
        popupWasOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        menuBar();
        showActorsTab = pendingActorsTab;
        pendingActorsTab = false;
        float top = ImGui::GetFrameHeight();
        float w = static_cast<float>(width);
        float h = static_cast<float>(height) - top;
        float leftWidth = std::clamp(w * 0.2f, 180.0f, 320.0f);
        float rightWidth = std::clamp(w * 0.24f, 220.0f, 400.0f);
        ImGuiWindowFlags fixed = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse;
        ImGui::SetNextWindowPos(ImVec2(0, top));
        ImGui::SetNextWindowSize(ImVec2(leftWidth, h));
        ImGui::Begin("Browser", nullptr, fixed);
        if (ImGui::BeginTabBar("browserTabs")) {
            if (ImGui::BeginTabItem(withIcon(icons::Actors, "Actors").c_str(), nullptr, showActorsTab || pendingTab == "actors" ? ImGuiTabItemFlags_SetSelected : 0)) {
                actorBrowser();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(withIcon(icons::Classes, "Classes").c_str(), nullptr, pendingTab == "classes" ? ImGuiTabItemFlags_SetSelected : 0)) {
                classBrowser();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(withIcon(icons::Textures, "Textures").c_str(), nullptr, pendingTab == "textures" ? ImGuiTabItemFlags_SetSelected : 0)) {
                textureBrowser();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(withIcon(icons::Brush, "Brush").c_str(), nullptr, pendingTab == "brush" ? ImGuiTabItemFlags_SetSelected : 0)) {
                builderPanel();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(withIcon(icons::Surface, "Surface").c_str(), nullptr, pendingTab == "surface" ? ImGuiTabItemFlags_SetSelected : 0)) {
                surfacePanel();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(withIcon(icons::Sounds, "Sounds").c_str(), nullptr, pendingTab == "sounds" ? ImGuiTabItemFlags_SetSelected : 0)) {
                soundBrowser();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(withIcon(icons::Music, "Music").c_str(), nullptr, pendingTab == "music" ? ImGuiTabItemFlags_SetSelected : 0)) {
                musicBrowser();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(withIcon(icons::Meshes, "Meshes").c_str(), nullptr, pendingTab == "meshes" ? ImGuiTabItemFlags_SetSelected : 0)) {
                meshBrowser();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        showActorsTab = false;
        pendingTab.clear();
        ImGui::End();
        ImGui::SetNextWindowPos(ImVec2(w - rightWidth, top));
        ImGui::SetNextWindowSize(ImVec2(rightWidth, h));
        ImGui::Begin("Properties", nullptr, fixed);
        propertiesPanel();
        ImGui::End();
        viewLayout(ImVec2(leftWidth, top), ImVec2(w - leftWidth - rightWidth, h));
        rebuildWindow();
        gridWindow();
        brushScaleWindow();
        texturePropertiesWindow();
        thumbnails.beginFrame(ImGui::GetTime());
        meshViewerWindow();
        scriptWindow();
        toolsWindows();
        builderWindows();
        if (ImGui::IsKeyPressed(ImGuiKey_F7, false)) {
            pendingCommand = "compilescripts changed";
        }
        finishDrag();
        moveSelectionWithKeys();
        editModeKeys();
        selectionChanged = false;
    }

    bool Editor::newMap(const std::string& name)
    {
        rune::UObject* package = rune::objects::packageObject(rune::Name(name));
        rune::UClass* infoClass = rune::objects::findClass("Engine.LevelInfo");
        rune::UClass* brushClass = rune::objects::findClass("Engine.Brush");
        rune::UClass* startClass = rune::objects::findClass("Engine.PlayerStart");
        rune::objects::flushLoads();
        if (!infoClass || !brushClass || !startClass) {
            status = "missing engine classes";
            return false;
        }
        auto create = [&](rune::UClass* cls, const char* objectName, uint32_t flags) {
            rune::UObject* object = rune::objects::newObject(cls, package, objectName ? rune::Name(objectName) : rune::Name(), flags);
            object->loaded = true;
            return object;
        };
        uint32_t editorOnly = EditorActorFlags | rune::RF_NotForClient | rune::RF_NotForServer;
        rune::ULevel* created = rune::cast<rune::ULevel>(create(rune::csg::nativeClass("Level"), "MyLevel", EditorActorFlags));
        created->model = rune::cast<rune::UModel>(create(rune::csg::nativeClass("Model"), nullptr, EditorActorFlags));
        rune::UObject* info = create(infoClass, nullptr, EditorActorFlags);
        rune::UObject* builder = create(brushClass, nullptr, editorOnly);
        rune::UModel* builderModel = rune::cast<rune::UModel>(create(rune::csg::nativeClass("Model"), nullptr, editorOnly));
        builderModel->polys = rune::cast<rune::UPolys>(create(rune::csg::nativeClass("Polys"), nullptr, EditorActorFlags));
        rune::csg::buildCube(*builderModel->polys, 256.0f, 256.0f, 256.0f, nullptr);
        rune::csg::updateBounds(*builderModel);
        rune::actor::Brush(builder) = builderModel;
        rune::brush::CsgOper(builder) = rune::csg::CsgActive;
        rune::UObject* start = create(startClass, nullptr, EditorActorFlags);
        rune::actor::Location(start) = { 0, 0, 0 };
        created->actors = { info, builder, start };
        for (rune::UObject* actor : created->actors) {
            rune::actor::Level(actor) = info;
        }
        return useLevel(created, name);
    }

    rune::UObject* Editor::levelInfo()
    {
        return level && !level->actors.empty() ? level->actors[0] : nullptr;
    }

    rune::UClass* Editor::resolveClass(const std::string& name)
    {
        if (name.find('.') != std::string::npos) {
            return rune::objects::findClass(name);
        }
        const char* prefixes[] = { "RuneI.", "Engine.", "" };
        for (const char* prefix : prefixes) {
            rune::UClass* cls = rune::objects::findClass(std::string(prefix) + name);
            if (cls) {
                return cls;
            }
        }
        return nullptr;
    }

    rune::UObject* Editor::spawnActor(rune::UClass* cls, const rune::Vector& location, const rune::Rotator& rotation, rune::UObject* templateActor)
    {
        rune::objects::flushLoads();
        rune::UObject* actor = rune::objects::newObject(cls, level->outermost(), rune::Name(), templateActor ? (templateActor->flags & ~0x02000000u) : EditorActorFlags);
        actor->loaded = true;
        if (templateActor) {
            cls->copyValue(actor->data, templateActor->data);
        }
        rune::actor::Location(actor) = location;
        rune::actor::Rotation(actor) = rotation;
        rune::actor::Level(actor) = levelInfo();
        *reinterpret_cast<rune::UObject**>(rune::actor::Region(actor)) = nullptr;
        if (templateActor && isBrush(templateActor)) {
            rune::UModel* source = rune::cast<rune::UModel>(rune::actor::Brush(templateActor));
            rune::UModel* model = rune::cast<rune::UModel>(rune::objects::newObject(rune::csg::nativeClass("Model"), level->outermost(), rune::Name(), source ? source->flags : EditorActorFlags));
            rune::UPolys* polys = rune::cast<rune::UPolys>(rune::objects::newObject(rune::csg::nativeClass("Polys"), level->outermost(), rune::Name(), EditorActorFlags));
            model->loaded = true;
            polys->loaded = true;
            if (source && source->polys) {
                polys->polys = source->polys->polys;
            }
            model->polys = polys;
            rune::csg::updateBounds(*model);
            rune::actor::Brush(actor) = model;
        }
        level->actors.push_back(actor);
        return actor;
    }

    void Editor::restoreRegions(bool restore)
    {
        for (auto& [actor, region] : savedRegions) {
            if (actor->destroyed || !actor->data) {
                continue;
            }
            if (restore) {
                std::memcpy(rune::actor::Region(actor), region.data(), sizeof(rune::PointRegion));
            } else {
                *reinterpret_cast<rune::UObject**>(rune::actor::Region(actor)) = nullptr;
            }
        }
    }

    bool Editor::saveTo(const std::filesystem::path& file)
    {
        restoreRegions(true);
        std::string error;
        bool ok = rune::mapwriter::saveMap(level, file, &error);
        restoreRegions(false);
        status = ok ? "saved " + file.filename().string() : "save failed: " + error;
        if (ok) {
            currentFile = file;
        }
        std::fprintf(stderr, "%s\n", status.c_str());
        return ok;
    }

    void Editor::launchGame(const std::filesystem::path& file)
    {
        std::string executable = gamePath.string();
        std::string map = file.string();
#ifdef _WIN32
        std::string quotedExecutable = "\"" + executable + "\"";
        std::string quotedMap = "\"" + map + "\"";
        const char* args[] = { quotedExecutable.c_str(), quotedMap.c_str(), nullptr };
        bool started = _spawnv(_P_NOWAIT, executable.c_str(), args) != -1;
#else
        char* args[] = { executable.data(), map.data(), nullptr };
        pid_t pid = 0;
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        if (log.originalStderr() >= 0) {
            posix_spawn_file_actions_adddup2(&actions, log.originalStderr(), 2);
        }
        bool started = posix_spawn(&pid, executable.c_str(), &actions, nullptr, args, environ) == 0;
        posix_spawn_file_actions_destroy(&actions);
#endif
        if (started) {
            status = "playing " + file.filename().string();
        } else {
            status = "cannot start " + executable;
        }
    }

    void Editor::captureRegions()
    {
        for (rune::UObject* actor : level->actors) {
            if (actor && !actor->destroyed && actor->data && actor->isA(rune::Name("Actor"))) {
                std::array<uint8_t, sizeof(rune::PointRegion)> region {};
                std::memcpy(region.data(), rune::actor::Region(actor), sizeof(rune::PointRegion));
                savedRegions.insert_or_assign(actor, region);
                *reinterpret_cast<rune::UObject**>(rune::actor::Region(actor)) = nullptr;
            }
        }
    }

    void Editor::geometryChanged()
    {
        renderer->flushLevel();
        refreshActors();
        buildEdges();
        selectedSurfs.clear();
        brushCache.clear();
    }

    void Editor::run()
    {
        int frameCount = 0;
        while (running) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                ImGui_ImplSDL2_ProcessEvent(&event);
                if (event.type == SDL_QUIT) {
                    running = false;
                }
            }
            if (!pendingCommand.empty()) {
                std::string pending = pendingCommand;
                pendingCommand.clear();
                command(pending);
            }
            int width = 0;
            int height = 0;
            SDL_GL_GetDrawableSize(window, &width, &height);
            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplSDL2_NewFrame();
            applyInput(frameCount);
            ImGui::NewFrame();
            frame(width, height);
            ImGui::Render();
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(0, 0, width, height);
            glClearColor(0.1f, 0.1f, 0.12f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            runScript(frameCount, width, height);
            frameCount++;
            if (options.frames > 0 && frameCount >= options.frames) {
                if (!options.screenshot.empty()) {
                    screenshot(width, height, options.screenshot);
                }
                running = false;
            }
            SDL_GL_SwapWindow(window);
        }
    }

    void Editor::screenshot(int width, int height, const std::string& path)
    {
        std::vector<uint8_t> raw(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
        std::vector<uint8_t> rgba(raw.size());
        size_t stride = static_cast<size_t>(width) * 4;
        for (size_t y = 0; y < static_cast<size_t>(height); y++) {
            std::copy_n(raw.data() + y * stride, stride, rgba.data() + (static_cast<size_t>(height) - 1 - y) * stride);
        }
        saveBmp(path, rgba, width, height);
    }
}
