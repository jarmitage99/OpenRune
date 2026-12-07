#include "editor/editor.h"

namespace rune::editor {
    rune::UObject* Editor::editBrush()
    {
        if (selected && isBrush(selected)) {
            return selected;
        }
        return builderBrush();
    }

    void Editor::noteMoved(rune::UObject* actor)
    {
        if (actor && actor->isA(rune::Name("Mover"))) {
            rune::brushedit::moverMoved(actor);
        }
    }

    bool Editor::brushTransform(const std::string& label, const std::function<void(rune::UObject*)>& edit)
    {
        rune::UObject* target = editBrush();
        if (!target) {
            status = "no brush to edit";
            return false;
        }
        history.begin(level, { target }, label);
        edit(target);
        history.commit();
        brushCache.erase(target);
        status = label;
        return true;
    }

    bool Editor::brushPolysEdit(const std::string& label, const std::function<bool(rune::UObject*, rune::UModel&)>& edit)
    {
        rune::UObject* target = editBrush();
        rune::UModel* model = target ? rune::cast<rune::UModel>(rune::actor::Brush(target)) : nullptr;
        if (!model) {
            status = "no brush to edit";
            return false;
        }
        rune::objects::ensureLoaded(model);
        rune::objects::flushLoads();
        if (!model->polys) {
            status = "brush has no polygons";
            return false;
        }
        rune::objects::ensureLoaded(model->polys);
        rune::objects::flushLoads();
        history.begin(level, { target, model, model->polys }, label);
        bool done = edit(target, *model);
        if (done) {
            history.commit();
        } else {
            history.cancel();
        }
        brushCache.erase(target);
        status = done ? label : label + " failed";
        return done;
    }

    bool Editor::clipCommand(const std::string& rest)
    {
        if (rest == "clear") {
            clipMarkers.clear();
            return true;
        }
        if (rest == "flip") {
            if (clipMarkers.size() < 2) {
                status = "flip needs two clip markers";
                return false;
            }
            std::swap(clipMarkers[0], clipMarkers[1]);
            return true;
        }
        rune::UObject* target = editBrush();
        rune::Vector base;
        rune::Vector normal;
        if (!target || !rune::brushedit::clipPlane(target, clipMarkers, clipViewAxis, base, normal)) {
            status = "clipping needs two clip markers in an orthographic view or three anywhere";
            return false;
        }
        if (rest != "split") {
            return brushPolysEdit("Brush clip", [&](rune::UObject*, rune::UModel& model) {
                return rune::brushedit::clipBrush(model, base, normal);
            });
        }
        if (target == builderBrush()) {
            status = "the builder brush cannot be split";
            return false;
        }
        rune::UModel* model = rune::cast<rune::UModel>(rune::actor::Brush(target));
        std::vector<rune::Poly> original = model->polys->polys;
        rune::UObject* copy = nullptr;
        bool done = brushPolysEdit("Brush split", [&](rune::UObject* actor, rune::UModel& kept) {
            if (!rune::brushedit::clipBrush(kept, base, normal)) {
                return false;
            }
            copy = spawnActor(actor->cls, rune::actor::Location(actor), rune::actor::Rotation(actor), actor);
            rune::UModel& other = *rune::cast<rune::UModel>(rune::actor::Brush(copy));
            other.polys->polys = original;
            if (!rune::brushedit::clipBrush(other, base, normal * -1.0f)) {
                level->actors.pop_back();
                copy->destroyed = true;
                copy = nullptr;
                return true;
            }
            level->actors.pop_back();
            auto position = std::find(level->actors.begin(), level->actors.end(), actor);
            level->actors.insert(position + 1, copy);
            return true;
        });
        if (copy) {
            refreshActors();
            status = "split into " + target->name.str() + " and " + copy->name.str();
        }
        return done;
    }

    bool Editor::brushEditCommand(const std::string& verb, const std::string& rest)
    {
        std::istringstream input(rest);
        if (verb == "mover") {
            std::string what;
            int key = 0;
            input >> what >> key;
            if (!selected || !selected->isA(rune::Name("Mover")) || what != "key") {
                status = "select a mover to choose its key";
                return false;
            }
            history.begin(level, { selected }, "Set mover keyframe");
            rune::brushedit::showKey(selected, key);
            history.commit();
            brushCache.erase(selected);
            status = "mover key " + std::to_string(rune::mover::KeyNum(selected));
            return true;
        }
        if (verb == "vertexmode") {
            bool on = rest.empty() ? editMode != 1 : rest != "0";
            return command(on ? "editmode vertex" : "editmode object");
        }
        if (verb == "clipmode") {
            clipMode = rest.empty() ? !clipMode : rest != "0";
            if (clipMode) {
                editMode = 0;
                componentSelection.clear();
            }
            return true;
        }
        if (verb == "clipmarker") {
            rune::Vector marker;
            input >> marker.x >> marker.y >> marker.z >> clipViewAxis;
            if (clipMarkers.size() >= 3) {
                clipMarkers.clear();
            }
            clipMarkers.push_back(marker);
            return true;
        }
        if (verb == "clip") {
            return clipCommand(rest);
        }
        if (verb == "vertexmove") {
            rune::Vector from;
            rune::Vector offset;
            input >> from.x >> from.y >> from.z >> offset.x >> offset.y >> offset.z;
            return brushPolysEdit("Vertex edit", [&](rune::UObject* actor, rune::UModel& model) {
                rune::Vector local = rune::brushedit::toLocal(actor, from);
                rune::Vector moved = rune::brushedit::toLocal(actor, from + offset) - local;
                if (rune::brushedit::moveVertices(model, { local }, moved) == 0) {
                    return false;
                }
                rune::brushedit::validate(model);
                return true;
            });
        }
        std::string what;
        input >> what;
        if (what == "scale") {
            rune::Vector scale { 1, 1, 1 };
            input >> scale.x >> scale.y >> scale.z;
            return brushTransform("Brush scale", [&](rune::UObject* actor) {
                rune::brushedit::setMainScale(actor, scale);
            });
        }
        if (what == "mirror") {
            std::string axis;
            input >> axis;
            int index = 2;
            if (axis == "x") {
                index = 0;
            } else if (axis == "y") {
                index = 1;
            }
            return brushTransform("Brush mirror " + axis, [&](rune::UObject* actor) {
                rune::brushedit::mirror(actor, index);
            });
        }
        if (what == "reset") {
            std::string part;
            input >> part;
            return brushTransform("Brush reset " + part, [&](rune::UObject* actor) {
                if (part == "rotation") {
                    rune::brushedit::resetRotation(actor);
                } else if (part == "scale") {
                    rune::brushedit::resetScale(actor);
                } else if (part == "pivot") {
                    rune::brushedit::resetPivot(actor);
                } else {
                    rune::brushedit::resetAll(actor);
                }
            });
        }
        if (what == "pivot") {
            rune::Vector point;
            std::string mode;
            input >> point.x >> point.y >> point.z >> mode;
            if (mode == "snapped") {
                point = snapped(point);
            }
            return brushTransform("Brush pivot", [&](rune::UObject* actor) {
                rune::brushedit::setPivot(actor, point);
            });
        }
        if (what == "applytransform") {
            return brushPolysEdit("Transform permanently", [&](rune::UObject* actor, rune::UModel&) {
                rune::brushedit::applyTransform(actor);
                return true;
            });
        }
        if (what == "snap") {
            rune::Vector grid = rune::brushbuilder::constraints().gridSize;
            return brushPolysEdit("Snap brush vertices", [&](rune::UObject* actor, rune::UModel&) {
                rune::brushedit::snapVertices(actor, grid);
                return true;
            });
        }
        status = "unknown brush command " + what;
        return false;
    }

    void Editor::brushMenuItems()
    {
        rune::UObject* target = editBrush();
        bool any = target != nullptr;
        ImGui::Separator();
        if (ImGui::MenuItem(withIcon(icons::Scale, "Scale...").c_str(), nullptr, false, any)) {
            rune::Vector scale = rune::brushedit::mainScale(target);
            brushScaleInput[0] = scale.x;
            brushScaleInput[1] = scale.y;
            brushScaleInput[2] = scale.z;
            showBrushScale = true;
        }
        if (ImGui::BeginMenu(withIcon(icons::Mirror, "Mirror").c_str(), any)) {
            if (ImGui::MenuItem("X Axis")) {
                command("brush mirror x");
            }
            if (ImGui::MenuItem("Y Axis")) {
                command("brush mirror y");
            }
            if (ImGui::MenuItem("Z Axis")) {
                command("brush mirror z");
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Reset", any)) {
            if (ImGui::MenuItem("Rotation")) {
                command("brush reset rotation");
            }
            if (ImGui::MenuItem("Scale")) {
                command("brush reset scale");
            }
            if (ImGui::MenuItem("Pivot")) {
                command("brush reset pivot");
            }
            if (ImGui::MenuItem("All")) {
                command("brush reset all");
            }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Transform Permanently", nullptr, false, any)) {
            command("brush applytransform");
        }
        if (ImGui::MenuItem("Snap Vertices to Grid", nullptr, false, any)) {
            command("brush snap");
        }
        ImGui::Separator();
        editModeMenuItems();
        if (ImGui::BeginMenu(withIcon(icons::Clip, "Clip").c_str())) {
            if (ImGui::MenuItem("Clip Tool", nullptr, clipMode)) {
                command(clipMode ? "clipmode 0" : "clipmode 1");
            }
            bool ready = clipMarkers.size() >= 2;
            if (ImGui::MenuItem("Clip Brush", nullptr, false, ready)) {
                command("clip");
            }
            if (ImGui::MenuItem("Split Brush", nullptr, false, ready && target != builderBrush())) {
                command("clip split");
            }
            if (ImGui::MenuItem("Flip Clip Side", nullptr, false, ready)) {
                command("clip flip");
            }
            if (ImGui::MenuItem("Delete Clip Markers", nullptr, false, !clipMarkers.empty())) {
                command("clip clear");
            }
            ImGui::EndMenu();
        }
    }

    void Editor::moverMenu()
    {
        bool mover = selected && selected->isA(rune::Name("Mover"));
        if (!ImGui::BeginMenu(withIcon(icons::Mover, "Mover").c_str(), mover)) {
            return;
        }
        int current = rune::mover::KeyNum(selected);
        for (int key = 0; key < 8; key++) {
            std::string label = key == 0 ? std::string("Key 0 (Base)") : "Key " + std::to_string(key);
            if (ImGui::MenuItem(label.c_str(), nullptr, key == current)) {
                command("mover key " + std::to_string(key));
            }
        }
        ImGui::EndMenu();
    }

    void Editor::brushScaleWindow()
    {
        if (!showBrushScale) {
            return;
        }
        if (!ImGui::Begin("Brush Scale", &showBrushScale, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::End();
            return;
        }
        ImGui::InputFloat("X", &brushScaleInput[0], 0.25f, 1.0f, "%.3f");
        ImGui::InputFloat("Y", &brushScaleInput[1], 0.25f, 1.0f, "%.3f");
        ImGui::InputFloat("Z", &brushScaleInput[2], 0.25f, 1.0f, "%.3f");
        if (ImGui::Button("Apply")) {
            char text[128];
            std::snprintf(text, sizeof(text), "brush scale %g %g %g", static_cast<double>(brushScaleInput[0]), static_cast<double>(brushScaleInput[1]), static_cast<double>(brushScaleInput[2]));
            command(text);
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset")) {
            command("brush reset scale");
            brushScaleInput[0] = 1.0f;
            brushScaleInput[1] = 1.0f;
            brushScaleInput[2] = 1.0f;
        }
        ImGui::SameLine();
        if (ImGui::Button("Close")) {
            showBrushScale = false;
        }
        ImGui::End();
    }

    rune::Vector Editor::orthoToWorld(const OrthoView& view, const ImVec2& point, const ImVec2& origin, const ImVec2& size, const rune::Vector& depth)
    {
        rune::Vector result = depth;
        componentRef(result, view.horizontal) = view.centerH + (point.x - origin.x - size.x * 0.5f) / view.zoom;
        componentRef(result, view.vertical) = view.centerV + (point.y - origin.y - size.y * 0.5f) / (view.zoom * view.verticalSign);
        return result;
    }

    bool Editor::brushEditOrtho(const OrthoView& view, const ImVec2& origin, const ImVec2& size, bool hovered)
    {
        ImDrawList* list = ImGui::GetWindowDrawList();
        ImGuiIO& io = ImGui::GetIO();
        int depthAxis = 3 - view.horizontal - view.vertical;
        rune::UObject* target = editBrush();
        rune::UModel* model = target ? rune::cast<rune::UModel>(rune::actor::Brush(target)) : nullptr;
        if (model && !model->polys) {
            model = nullptr;
        }
        rune::Vector depth = target ? rune::actor::Location(target) : rune::Vector {};
        if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < 16.0f) {
            orthoClickWorld = orthoToWorld(view, io.MousePos, origin, size, depth);
            ImGui::OpenPopup("brushEditContext");
        }
        if (ImGui::BeginPopup("brushEditContext")) {
            selectionContextItems();
            ImGui::Separator();
            char point[96];
            std::snprintf(point, sizeof(point), "%g %g %g", static_cast<double>(orthoClickWorld.x), static_cast<double>(orthoClickWorld.y), static_cast<double>(orthoClickWorld.z));
            if (ImGui::MenuItem("Pivot Here", nullptr, false, target != nullptr)) {
                command(std::string("brush pivot ") + point);
            }
            if (ImGui::MenuItem("Pivot Snapped", nullptr, false, target != nullptr)) {
                command(std::string("brush pivot ") + point + " snapped");
            }
            if (ImGui::MenuItem("Reset Pivot", nullptr, false, target != nullptr)) {
                command("brush reset pivot");
            }
            if (ImGui::MenuItem("Add Clip Marker Here")) {
                rune::Vector marker = snapped(orthoClickWorld);
                componentRef(marker, depthAxis) = component(orthoClickWorld, depthAxis);
                char text[128];
                std::snprintf(text, sizeof(text), "clipmarker %g %g %g %d", static_cast<double>(marker.x), static_cast<double>(marker.y), static_cast<double>(marker.z), depthAxis);
                command(text);
            }
            ImGui::EndPopup();
        }
        auto project = [&](const rune::Vector& world, ImVec2& out) {
            out = orthoToScreen(view, world, origin, size);
            return true;
        };
        if (editMode != 0 && model) {
            std::vector<rune::Vector> hoverWorld;
            if (hovered && !vertexDragging) {
                std::vector<std::vector<rune::Vector>> candidates = handlesAt(project, io.MousePos, false);
                if (!candidates.empty()) {
                    for (const rune::Vector& vertex : candidates.front()) {
                        hoverWorld.push_back(rune::brushedit::toWorld(target, vertex));
                    }
                }
            }
            drawComponents(list, project, hoverWorld, false);
        }
        drawDimensions(list, view, origin, size);
        for (size_t i = 0; i < clipMarkers.size(); i++) {
            ImVec2 p = orthoToScreen(view, clipMarkers[i], origin, size);
            list->AddCircleFilled(p, 4.0f, IM_COL32(80, 255, 80, 255));
            list->AddText(ImVec2(p.x + 6, p.y - 14), IM_COL32(80, 255, 80, 255), std::to_string(i + 1).c_str());
        }
        if (clipMarkers.size() >= 2) {
            ImVec2 a = orthoToScreen(view, clipMarkers[0], origin, size);
            ImVec2 b = orthoToScreen(view, clipMarkers[1], origin, size);
            float dx = b.x - a.x;
            float dy = b.y - a.y;
            float length = std::sqrt(dx * dx + dy * dy);
            if (length > 0.5f) {
                float reach = (size.x + size.y) / length;
                list->AddLine(ImVec2(a.x - dx * reach, a.y - dy * reach), ImVec2(b.x + dx * reach, b.y + dy * reach), IM_COL32(80, 255, 80, 160));
            }
        }
        bool consumed = false;
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (clipMode) {
                rune::Vector marker = snapped(orthoToWorld(view, io.MousePos, origin, size, depth));
                componentRef(marker, depthAxis) = component(depth, depthAxis);
                char text[128];
                std::snprintf(text, sizeof(text), "clipmarker %g %g %g %d", static_cast<double>(marker.x), static_cast<double>(marker.y), static_cast<double>(marker.z), depthAxis);
                command(text);
                consumed = true;
            } else if (editMode != 0 && model && !history.recording()) {
                handleCycle = handlesAt(project, io.MousePos, false);
                if (!handleCycle.empty()) {
                    auto chosenBefore = std::find_if(handleCycle.begin(), handleCycle.end(), [&](const std::vector<rune::Vector>& candidate) {
                        return componentSelection.size() == 1 && sameElement(candidate, componentSelection[0]);
                    });
                    cycleOnRelease = !io.KeyCtrl && handleCycle.size() > 1 && chosenBefore != handleCycle.end();
                    std::vector<rune::Vector> picked = chosenBefore != handleCycle.end() ? *chosenBefore : handleCycle.front();
                    chooseComponent(picked, io.KeyCtrl);
                    history.begin(level, { target, model, model->polys }, "Vertex edit");
                    vertexDragPolys = model->polys->polys;
                    vertexDragging = true;
                    vertexDragView = &view;
                    vertexDragStart = rune::brushedit::toWorld(target, picked[0]);
                    vertexDragRaw = vertexDragStart;
                    consumed = true;
                } else if (!io.KeyCtrl) {
                    componentSelection.clear();
                }
            }
        }
        if (vertexDragging && vertexDragView == &view && model) {
            componentRef(vertexDragRaw, view.horizontal) += io.MouseDelta.x / view.zoom;
            componentRef(vertexDragRaw, view.vertical) += io.MouseDelta.y / view.zoom * view.verticalSign;
            rune::Vector moved = snapped(vertexDragRaw);
            componentRef(moved, depthAxis) = component(vertexDragStart, depthAxis);
            rune::Vector offset = rune::brushedit::toLocal(target, moved) - rune::brushedit::toLocal(target, vertexDragStart);
            std::vector<rune::Vector> chosen = componentVertices();
            model->polys->polys = vertexDragPolys;
            rune::brushedit::moveVertices(*model, chosen, offset);
            brushCache.erase(target);
            rune::Vector delta = moved - vertexDragStart;
            if (offset.sizeSquared() > 0.0001f) {
                drawReadout(withIcon(icons::Move, (formatNumber(delta.x) + ", " + formatNumber(delta.y) + ", " + formatNumber(delta.z) + "   " + icons::Ruler + " " + formatNumber(delta.size())).c_str()));
            }
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                vertexDragging = false;
                if (offset.sizeSquared() > 0.0001f) {
                    rune::brushedit::validate(*model);
                    for (std::vector<rune::Vector>& element : componentSelection) {
                        for (rune::Vector& vertex : element) {
                            vertex += offset;
                        }
                    }
                    history.commit();
                    status = "moved " + std::to_string(chosen.size()) + " brush vertices";
                } else {
                    rune::csg::updateBounds(*model);
                    history.cancel();
                    if (cycleOnRelease) {
                        auto current = std::find(handleCycle.begin(), handleCycle.end(), componentSelection.front());
                        size_t next = current == handleCycle.end() ? 0 : static_cast<size_t>(current - handleCycle.begin() + 1) % handleCycle.size();
                        componentSelection = { handleCycle[next] };
                        status = "cycled to " + std::to_string(next + 1) + " of " + std::to_string(handleCycle.size()) + " overlapping";
                    }
                }
                cycleOnRelease = false;
            }
        }
        return consumed;
    }
}
