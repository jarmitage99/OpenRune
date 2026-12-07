#pragma once

#include "audio/audio.h"
#include "core/config.h"
#include "core/objects.h"
#include "editor/icons.h"
#include "editor/log_capture.h"
#include "editor/script_workspace.h"
#include "engine/actor.h"
#include "engine/actor_search.h"
#include "engine/brush_builder.h"
#include "engine/brush_edit.h"
#include "engine/bsp.h"
#include "engine/csg.h"
#include "engine/editor_history.h"
#include "engine/editor_ops.h"
#include "engine/editor_views.h"
#include "engine/extra_builders.h"
#include "engine/floor_lofter.h"
#include "engine/shape_editor.h"
#include "engine/special_brush.h"
#include "engine/fractal_paint.h"
#include "engine/lightmap_builder.h"
#include "engine/map_check.h"
#include "engine/mesh.h"
#include "engine/map_writer.h"
#include "engine/path_builder.h"
#include "engine/property_edit.h"
#include "engine/props_engine.h"
#include "engine/surface_select.h"
#include "engine/resources.h"
#include "engine/world.h"
#include "render/scene_renderer.h"
#include "render/texture_cache.h"

#include <SDL.h>
#include <glad/gl.h>
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl2.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rune::editor {
    constexpr uint32_t EditorActorFlags = rune::RF_Transactional | 0x00070000;

    struct Options {
        std::string map = "RagnarVillage";
        std::string blankMap;
        std::string screenshot;
        std::string select;
        std::vector<std::pair<int, std::string>> actions;
        int frames = -1;
        int width = 1600;
        int height = 900;
    };

    inline void saveBmp(const std::string& path, std::vector<uint8_t>& rgba, int width, int height)
    {
        SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormatFrom(rgba.data(), width, height, 32, width * 4, SDL_PIXELFORMAT_ABGR8888);
        SDL_SaveBMP(surface, path.c_str());
        SDL_FreeSurface(surface);
    }

    inline std::string lower(const std::string& text)
    {
        std::string result = text;
        for (char& c : result) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return result;
    }

    inline std::filesystem::path userMapsDirectory()
    {
        return rune::config::userDirectory() / "Maps";
    }

    inline ImGuiKey keyNamed(const std::string& name)
    {
        for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; key++) {
            if (lower(ImGui::GetKeyName(static_cast<ImGuiKey>(key))) == lower(name)) {
                return static_cast<ImGuiKey>(key);
            }
        }
        return ImGuiKey_None;
    }

    inline ImGuiKey modifierFor(ImGuiKey key)
    {
        if (key == ImGuiKey_LeftShift || key == ImGuiKey_RightShift) {
            return ImGuiMod_Shift;
        }
        if (key == ImGuiKey_LeftCtrl || key == ImGuiKey_RightCtrl) {
            return ImGuiMod_Ctrl;
        }
        if (key == ImGuiKey_LeftAlt || key == ImGuiKey_RightAlt) {
            return ImGuiMod_Alt;
        }
        return ImGuiKey_None;
    }

    inline std::string withIcon(const char* icon, const char* text)
    {
        return std::string(icon) + "  " + text;
    }

    inline std::string formatNumber(float value)
    {
        char text[32];
        std::snprintf(text, sizeof(text), "%g", static_cast<double>(std::round(value * 10.0f) / 10.0f));
        return text;
    }

    inline bool sameElement(const std::vector<rune::Vector>& a, const std::vector<rune::Vector>& b)
    {
        if (a.size() != b.size()) {
            return false;
        }
        return std::all_of(a.begin(), a.end(), [&](const rune::Vector& vertex) {
            return std::any_of(b.begin(), b.end(), [&](const rune::Vector& other) {
                return (other - vertex).sizeSquared() < 0.01f;
            });
        });
    }

    struct Edge {
        rune::Vector a;
        rune::Vector b;
    };

    struct ComponentCache {
        rune::UObject* brush = nullptr;
        int mode = -1;
        uint64_t signature = 0;
        std::vector<std::vector<rune::Vector>> elements;
        std::vector<rune::Vector> centers;
        std::vector<rune::Poly> polys;
    };

    struct OrthoView {
        const char* title;
        int horizontal;
        int vertical;
        float verticalSign;
        float centerH = 0;
        float centerV = 0;
        float zoom = 0.08f;
    };

    struct ViewPane {
        rune::editorviews::PaneKind kind = rune::editorviews::PaneKind::Top;
        rune::RenderMode mode = rune::RenderMode::Textured;
        bool shared = true;
        OrthoView ortho {};
        rune::Vector location;
        rune::Rotator rotation;
        uint32_t framebuffer = 0;
        uint32_t colorTexture = 0;
        uint32_t depthBuffer = 0;
        int fbWidth = 0;
        int fbHeight = 0;
    };

    using SpecialPreset = rune::specialbrush::Preset;

    struct InputEvent {
        int frame = 0;
        int type = 0;
        float x = 0;
        float y = 0;
        int button = 0;
        bool down = false;
        ImGuiKey key = ImGuiKey_None;
        std::string view;
        std::string text;
    };

    struct ScriptDocument {
        rune::UClass* cls = nullptr;
        std::string text;
        std::string compiled;
        std::vector<size_t> lineStarts;
        std::vector<uint8_t> commentState;
        float width = 0;
        int jumpLine = 0;
        bool scrollPending = false;
        int cursor = 0;
        int lastCursor = -1;
    };

    inline float component(const rune::Vector& v, int axis)
    {
        if (axis == 0) {
            return v.x;
        }
        if (axis == 1) {
            return v.y;
        }
        return v.z;
    }

    inline float& componentRef(rune::Vector& v, int axis)
    {
        if (axis == 0) {
            return v.x;
        }
        if (axis == 1) {
            return v.y;
        }
        return v.z;
    }

    class Editor {
    public:
        Editor(SDL_Window* target, const Options& settings, const std::filesystem::path& gameExecutable);
        ~Editor();

        Editor(const Editor&) = delete;
        Editor& operator=(const Editor&) = delete;

        void start();
        bool openMapFile(const std::filesystem::path& file);
        bool openMap(const std::string& mapName);
        bool useLevel(rune::ULevel* newLevel, const std::string& mapName);
        void refreshActors();
        void placeCamera();
        void focusSelected();
        void select(rune::UObject* actor);
        void buildEdges();
        void buildClassTree();
        std::vector<Edge> brushEdges(rune::UObject* actor);
        const std::vector<Edge>& cachedBrushEdges(rune::UObject* actor);
        ImU32 brushColor(rune::UObject* actor);
        rune::UObject* builderBrush();
        bool isBrush(rune::UObject* actor);
        void ensureFramebuffer(int width, int height);
        void releaseFramebuffer();
        void renderPerspective(int width, int height);
        bool projectCamera(const rune::Vector& point, rune::Vector& out);
        ImVec2 cameraToScreen(const rune::Vector& camera, const ImVec2& origin, const ImVec2& size);
        void drawPerspectiveLine(ImDrawList* list, const rune::Vector& a, const rune::Vector& b, const ImVec2& origin, const ImVec2& size, ImU32 color);
        void drawCylinder(ImDrawList* list, rune::UObject* actor, const ImVec2& origin, const ImVec2& size);
        rune::Vector rayDirection(const ImVec2& mouse, const ImVec2& origin, const ImVec2& size);
        rune::UObject* pickPerspective(const ImVec2& mouse, const ImVec2& origin, const ImVec2& size);
        int32_t pickSurface(const rune::Vector& direction);
        void drawSelectedSurfaces(ImDrawList* list, const ImVec2& origin, const ImVec2& size);
        void perspectiveWindow(const ImVec2& position, const ImVec2& size);
        ImVec2 orthoToScreen(const OrthoView& view, const rune::Vector& point, const ImVec2& origin, const ImVec2& size);
        void orthoWindow(OrthoView& view, const ImVec2& position, const ImVec2& size);
        void finishDrag();
        void moveSelectionWithKeys();
        void actorBrowser();
        void classNode(rune::UClass* cls);
        void classBrowser();
        void newClassPopup();
        void openDocument(rune::UClass* cls, int line);
        void refreshClasses();
        bool compileScripts(bool all);
        void scriptView(ScriptDocument& document, float height);
        void scriptWindow();
        void loadTexturePackage(const std::string& packageName);
        void textureBrowser();
        bool editableType(const rune::UProperty* property);
        void transformPanel();
        void trackEdit(const std::string& label);
        void propertiesPanel();
        bool setProperty(rune::UObject* actor, rune::UProperty* property, int32_t index, const std::string& value);
        void propertyRow(rune::UProperty* property, int32_t index);
        void valueEditor(rune::UObject* object, rune::UProperty* property, uint8_t* memory, const void* key, bool tracked, const std::function<bool(const std::string&)>& apply);
        void objectPropertyRow(rune::UObject* object, rune::UProperty* property, int32_t index, bool tracked);
        void builderPanel();
        std::vector<rune::UClass*> moverClasses();
        void surfacePanel();
        void rebuildWindow();
        void gridWindow();
        rune::Vector snapped(const rune::Vector& location);
        void menuBar();
        void frame(int width, int height);
        bool newMap(const std::string& name);
        rune::UObject* levelInfo();
        rune::UClass* resolveClass(const std::string& name);
        rune::UObject* spawnActor(rune::UClass* cls, const rune::Vector& location, const rune::Rotator& rotation, rune::UObject* templateActor);
        void restoreRegions(bool restore);
        bool saveTo(const std::filesystem::path& file);
        void launchGame(const std::filesystem::path& file);
        void captureRegions();
        void geometryChanged();
        bool surfaceEdit(const std::string& label, const std::function<void(rune::UModel&)>& edit);
        void surfaceSelectMenu();
        void surfacePopup();
        bool polySelect(const std::string& line);
        bool textureCommand(const std::string& verb, const std::string& rest);
        void texturePropertiesWindow();
        std::set<int32_t> surfMemory;
        rune::UObject* propertiesTexture = nullptr;
        bool showTextureProperties = false;
        std::vector<std::string> textureGroupNames;
        int textureGroupChoice = -1;
        bool scrollToTexture = false;
        bool runBrushBuilder(const std::string& line);
        bool pathsCommand(const std::string& line);
        bool command(const std::string& line);
        void printState();
        bool expect(const std::string& rest);
        void scheduleAction(int frame, const std::string& action);
        void applyInput(int frameNumber);
        void runScript(int frameNumber, int width, int height);
        void run();
        void screenshot(int width, int height, const std::string& path);

        SDL_Window* window;
        Options options;
        std::filesystem::path gamePath;
        std::unique_ptr<rune::SceneRenderer> renderer;
        rune::ULevel* level = nullptr;
        std::vector<rune::UObject*> actors;
        std::vector<Edge> edges;
        std::unordered_map<rune::UObject*, std::vector<Edge>> brushCache;
        std::unordered_map<rune::UObject*, std::array<uint8_t, sizeof(rune::PointRegion)>> savedRegions;
        std::vector<std::string> mapNames;
        std::vector<std::string> texturePackages;
        std::string texturePackage;
        std::vector<rune::UObject*> textureList;
        rune::UObject* currentTexture = nullptr;
        std::string currentMap;
        std::filesystem::path currentFile;
        std::string pendingCommand;
        std::string pendingTab;
        std::string status;
        std::map<rune::UClass*, std::vector<rune::UClass*>> classChildren;
        rune::UClass* actorClass = nullptr;
        rune::UClass* placeClass = nullptr;
        rune::UObject* selected = nullptr;
        std::set<int32_t> selectedSurfs;
        bool surfaceMode = false;
        bool selectionChanged = false;
        bool dragging = false;
        rune::Vector dragStart;
        rune::Vector dragRaw;
        const void* editingKey = nullptr;
        rune::UObject* editingObject = nullptr;
        bool focusEdit = false;
        std::array<char, 512> editBuffer {};
        std::array<char, 128> filter {};
        std::array<char, 128> saveName {};
        std::array<char, 256> brushFile {};
        bool brushMerge = true;
        bool editableOnly = false;
        bool showActorsTab = false;
        bool pendingActorsTab = false;
        rune::Vector cameraLocation;
        rune::Rotator cameraRotation;
        float fov = 90.0f;
        float moveSpeed = 800.0f;
        std::array<OrthoView, 3> orthoViews {};
        ImVec2 perspectiveOrigin;
        ImVec2 perspectiveSize;
        std::map<std::string, std::pair<ImVec2, ImVec2>> viewRects;
        uint32_t framebuffer = 0;
        uint32_t colorTexture = 0;
        uint32_t depthBuffer = 0;
        int fbWidth = 0;
        int fbHeight = 0;
        bool running = true;
        int failedExpectations = 0;
        int passedExpectations = 0;
        rune::EditorHistory history;
        rune::csg::RebuildOptions rebuildOptions;
        size_t builderChoice = 0;
        std::vector<rune::brushbuilder::ExtraBuilder> extraBuilderList;
        size_t specialChoice = 0;
        size_t moverChoice = 0;
        int panStep[2] = { 16, 0 };
        float scaleValues[2] = { 1.0f, 1.0f };
        bool showRebuild = false;
        bool showGrid = false;
        bool lightSelectedOnly = false;
        int thumbnailSize = 64;
        rune::TextureCache thumbnails;
        int pathOptimization = 1;
        std::vector<SpecialPreset> specialPresets = rune::specialbrush::presets();
        rune::editor::ScriptWorkspace scripts;
        std::vector<ScriptDocument> documents;
        int activeDocument = -1;
        int selectDocument = -1;
        bool showScripts = false;
        bool showAllClasses = false;
        std::array<char, 64> newPackage {};
        std::array<char, 64> newClassName {};
        std::vector<InputEvent> inputEvents;
        std::vector<std::pair<int, std::string>> scriptActions;
        ImVec2 scriptedMouse;
        bool hasScriptedMouse = false;

        void brushMenuItems();
        void moverMenu();
        void brushScaleWindow();
        rune::UObject* editBrush();
        bool brushEditCommand(const std::string& verb, const std::string& rest);
        bool brushTransform(const std::string& label, const std::function<void(rune::UObject*)>& edit);
        bool brushPolysEdit(const std::string& label, const std::function<bool(rune::UObject*, rune::UModel&)>& edit);
        bool clipCommand(const std::string& rest);
        bool brushEditOrtho(const OrthoView& view, const ImVec2& origin, const ImVec2& size, bool hovered);
        rune::Vector orthoToWorld(const OrthoView& view, const ImVec2& point, const ImVec2& origin, const ImVec2& size, const rune::Vector& depth);
        void noteMoved(rune::UObject* actor);
        bool clipMode = false;
        bool showBrushScale = false;
        float brushScaleInput[3] = { 1.0f, 1.0f, 1.0f };
        std::vector<rune::Poly> vertexDragPolys;
        bool vertexDragging = false;
        const OrthoView* vertexDragView = nullptr;
        rune::Vector vertexDragStart;
        rune::Vector vertexDragRaw;
        std::vector<rune::Vector> clipMarkers;
        int clipViewAxis = 2;
        rune::Vector orthoClickWorld;

        std::vector<std::vector<rune::Vector>> brushComponents(const rune::UModel& model);
        const ComponentCache& componentCache();
        std::vector<rune::Vector> componentVertices();
        void chooseComponent(const std::vector<rune::Vector>& element, bool toggle);
        std::vector<std::vector<rune::Vector>> handlesAt(const std::function<bool(const rune::Vector&, ImVec2&)>& project, const ImVec2& mouse, bool occlude);
        bool handleOccluded(const std::vector<rune::Poly>& polys, const rune::Vector& world);
        std::vector<rune::Vector> cycleChoice(const std::vector<std::vector<rune::Vector>>& candidates);
        void drawComponents(ImDrawList* list, const std::function<bool(const rune::Vector&, ImVec2&)>& project, const std::vector<rune::Vector>& hoveredWorld, bool occlude);
        std::vector<rune::Vector> hoveredComponent(const ImVec2& mouse);
        bool perspectivePoint(const rune::Vector& world, ImVec2& out);
        void drawReadout(const std::string& text);
        void drawDimensions(ImDrawList* list, const OrthoView& view, const ImVec2& origin, const ImVec2& size);
        bool pickPerspectiveComponent(const ImVec2& mouse, const ImVec2& origin, const ImVec2& size, bool toggle);
        void gizmoMatrices(const ImVec2& size, float* view, float* projection);
        bool componentGizmo(const ImVec2& origin, const ImVec2& size);
        bool editToolbar(const ImVec2& origin);
        void editModeKeys();
        void editModeMenuItems();
        bool componentCommand(const std::string& verb, const std::string& rest);
        int editMode = 0;
        std::vector<std::vector<rune::Vector>> componentSelection;
        bool componentDragging = false;
        std::array<float, 16> componentMatrix {};
        rune::Vector componentPivot;
        rune::Vector componentNormal;
        std::vector<std::vector<rune::Vector>> handleCycle;
        bool cycleOnRelease = false;
        bool popupWasOpen = false;
        ComponentCache cachedComponents;

        void valueRows(rune::UObject* object, rune::UProperty* property, uint8_t* memory, const std::string& label, bool tracked, const std::function<bool(const std::string&)>& apply);
        bool memberEdit(rune::UObject* object, const std::string& label, bool tracked, const std::function<bool()>& edit);
        void objectPropertyTable(rune::UObject* object);
        void runMapCheck();
        void resultsWindow();
        void logWindow();
        void findWindow();
        bool findNext();
        void levelPropertiesWindow();
        void toolsWindows();
        bool toolsCommand(const std::string& verb, const std::string& rest);
        LogCapture log;
        std::vector<rune::mapcheck::Issue> checkResults;
        bool showResults = false;
        bool showLog = false;
        bool showFind = false;
        bool showLevelProperties = false;
        bool logScrollToEnd = true;
        std::array<char, 256> logCommand {};
        rune::actorsearch::Query findQuery;
        std::array<std::array<char, 64>, 4> findFields {};

        void viewLayout(const ImVec2& position, const ImVec2& size);
        void paneMenu(size_t index);
        void setPaneKind(size_t index, rune::editorviews::PaneKind kind);
        void swapPaneCamera(ViewPane& pane);
        void syncPanes();
        void releasePanes();
        bool viewCommand(const std::string& verb, const std::string& rest);
        void drawOrthoPaths(ImDrawList* list, const OrthoView& view, const ImVec2& origin, const ImVec2& size);
        void drawPerspectivePaths(ImDrawList* list, const ImVec2& origin, const ImVec2& size);
        bool drawActorIcon(ImDrawList* list, rune::UObject* actor, const ImVec2& point, float zoom);
        std::array<ViewPane, 4> panes;
        int maximizedPane = -1;
        bool showPaths = false;
        bool showActorIcons = true;
        rune::RenderMode perspectiveMode = rune::RenderMode::Textured;
        std::string paneTitle;
        std::string paneKey;
        size_t currentPane = 0;

        bool isSelected(rune::UObject* actor);
        std::vector<rune::UObject*> selectionList();
        std::vector<rune::UObject*> editableSelection();
        void setSelection(const std::vector<rune::UObject*>& chosen);
        void toggleSelect(rune::UObject* actor);
        void clickSelect(rune::UObject* actor, bool toggle);
        bool selectionCommand(const std::string& verb, const std::string& rest);
        void translateSelection(const rune::Vector& delta);
        void rotateSelection(const rune::Rotator& delta);
        bool actorHidden(rune::UObject* actor, const OrthoView& view);
        bool zClipEdge(const OrthoView& view, Edge& edge);
        void drawSelectionPerspective(ImDrawList* list, const ImVec2& origin, const ImVec2& size);
        bool perspectiveGizmo(const ImVec2& origin, const ImVec2& size);
        void perspectiveContext(const ImVec2& mouse, const ImVec2& origin, const ImVec2& size);
        void orthoPress(const OrthoView& view, rune::UObject* best);
        void orthoBox(const OrthoView& view, const ImVec2& origin, const ImVec2& size);
        void orthoRightClick(const OrthoView& view, const ImVec2& origin, const ImVec2& size, bool hovered);
        void selectionContextItems();
        void addHereItems();
        void selectionPopup();
        void multiPropertiesPanel();
        void selectionEditItems();
        void actorMenu();
        void selectionViewItems();
        void t3dFileItems();
        std::unordered_set<rune::UObject*> selectedActors;
        rune::UObject* contextActor = nullptr;
        rune::Vector contextPoint;
        bool boxSelecting = false;
        const OrthoView* boxView = nullptr;
        ImVec2 boxStart;
        bool zClip = false;
        float zClipRange[2] = { -256.0f, 256.0f };
        int gizmoMode = 1;
        bool gizmoActive = false;
        rune::Vector gizmoStart;
        rune::Rotator gizmoStartRotation;
        rune::Vector gizmoStartScale;
        std::array<char, 256> t3dFile {};

        std::vector<rune::UObject*> contentObjects(const std::string& packageName, const std::vector<std::string>& classNames);
        void showTexturePackage(const std::string& packageName);
        void showSoundPackage(const std::string& packageName);
        void showMusicPackage(const std::string& packageName);
        void showMeshPackage(const std::string& packageName);
        void viewMesh(rune::UObject* object);
        bool ensureAudio();
        void contentPackagesMenu();
        void openContentDialog(const char* name);
        void textureContentTools();
        void soundBrowser();
        void musicBrowser();
        void meshBrowser();
        void drawMesh(ImDrawList* list, const ImVec2& origin, const ImVec2& size);
        void meshViewerWindow();
        void fractalPaintPanel();
        bool paintFractal(int32_t x, int32_t y, bool left, bool right);
        bool runContentImport(const std::string& rest, const std::string& execCommand, std::string& packageName);
        bool contentCommand(const std::string& verb, const std::string& rest, bool& result);
        std::vector<std::string> contentModified;
        std::string contentDialog;
        std::vector<std::string> soundPackages;
        std::string soundPackage;
        std::vector<rune::UObject*> soundList;
        rune::UObject* currentSound = nullptr;
        int32_t soundVoice = 0;
        std::vector<std::string> musicPackages;
        std::string musicPackage;
        std::vector<rune::UObject*> musicList;
        rune::UObject* currentMusic = nullptr;
        std::vector<std::string> meshPackages;
        std::string meshPackage;
        std::vector<rune::UObject*> meshList;
        rune::UMesh* currentMesh = nullptr;
        std::vector<rune::UObject*> meshSkins;
        rune::Name meshSequence;
        float meshFrame = 0;
        float meshYaw = 0;
        float meshPitch = 0;
        float meshZoom = 1;
        bool meshPlaying = false;
        bool meshWire = false;
        bool showMeshViewer = false;
        bool audioReady = false;
        std::vector<rune::UClass*> textureClasses;
        int newTextureClass = 0;
        int newUSize = 8;
        int newVSize = 8;
        std::array<char, 512> importFile {};
        std::array<char, 512> importData {};
        std::array<char, 64> importPackage {};
        std::array<char, 64> importGroup {};
        std::array<char, 64> importName {};
        std::array<char, 128> importDetail {};
        std::array<float, 3> importScale { 1.0f, 1.0f, 1.0f };
        bool importMips = true;
        bool importMasked = false;
        bool importLod = true;
        rune::fractalpaint::PaintState paintState;

        bool applyBuilder(const std::string& label, const std::function<bool(rune::UObject*, std::string*)>& build);
        void builderMenuItems();
        void builderToolsMenuItems();
        void builderWindows();
        bool builderCommand(const std::string& verb, const std::string& rest);
        bool floorCommand(std::istringstream& input);
        bool shapeCommand(std::istringstream& input);
        void shapeEditorWindow();
        void shapeCanvas();
        void splitSelectedSides();
        void deleteSelectedVertices();
        void floorLofterWindow();
        void heightMapWindow();
        void addSpecialWindow();
        bool showShapeEditor = false;
        bool showFloorLofter = false;
        bool showHeightMap = false;
        bool showAddSpecial = false;
        rune::shapeeditor::Document shapeDocument = rune::shapeeditor::newDocument();
        std::vector<std::pair<size_t, size_t>> shapeSelection;
        std::vector<rune::shapeeditor::Point> shapeDragOrigins;
        rune::shapeeditor::Point shapeDragStart;
        rune::shapeeditor::Point shapeDragPivot;
        rune::shapeeditor::Point shapeContextPoint;
        bool shapeOriginSelected = false;
        bool shapeDragging = false;
        int shapeGrid = 16;
        float shapeZoom = 1.0f;
        ImVec2 shapePan;
        std::array<char, 256> shapeFile {};
        int shapeDepth = 256;
        int shapePointDepth = 256;
        int shapeBevelDepth = 128;
        int shapeBevelCap = 32;
        int shapeRevolveTotal = 8;
        int shapeRevolveSides = 4;
        rune::brushbuilder::FloorGrid floorGrid;
        int floorNewSize[3] = { 4, 4, 64 };
        int floorRow = 0;
        int floorDragVertex = -1;
        std::array<char, 256> floorImage {};
        std::array<char, 256> heightMapFile {};
        double heightMapCell = 64;
        double heightMapScale = 2;
        double heightMapBase = 64;
        rune::specialbrush::Options specialOptions;

        void classActions();
        void classContextMenu(rune::UClass* cls);
        void classDefaultsWindow();
        bool classCommand(const std::string& verb, const std::string& rest);
        void loadDocumentText(rune::UClass* cls, int line, const std::string& script);
        rune::UClass* defaultsClass = nullptr;
        rune::UClass* classMenuTarget = nullptr;
        ImGuiID classMenuId = 0;
        bool classMenuRequest = false;
        bool showClassDefaults = false;
        bool openNewClass = false;
        bool openLoadClass = false;
        std::array<char, 512> loadClassFile {};
    };
}
