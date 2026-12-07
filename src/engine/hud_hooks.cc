#include "core/objects.h"
#include "core/vm.h"
#include "engine/props_engine.h"
#include "engine/resources.h"

#include <algorithm>
#include <string>
#include <unordered_map>

namespace rune {
    namespace {
        std::unordered_map<UObject*, float> bloodBarTops;

        UFunction* hookedFunction(Frame& stack)
        {
            return cast<UFunction>(stack.node);
        }

        float floatProperty(UObject* object, const char* name)
        {
            uint8_t* address = object->propertyAddress(Name(name));
            return address ? *reinterpret_cast<float*>(address) : 0.0f;
        }

        UObject* objectProperty(UObject* object, const char* name)
        {
            uint8_t* address = object->propertyAddress(Name(name));
            return address ? *reinterpret_cast<UObject**>(address) : nullptr;
        }

        void drawStrength(UObject* self, Frame& stack, void*)
        {
            UObject* canvas = vm::get<UObject*>(stack);
            int32_t x = vm::get<int32_t>(stack);
            int32_t y = vm::get<int32_t>(stack);
            vm::finish(stack);
            UObject* owner = actor::Owner(self);
            bool sark = owner && owner->isA(Name("SarkRagnar"));
            UTexture* full = cast<UTexture>(objects::loadObject(sark ? "RuneI.SarkBloodFull" : "RuneI.BloodFull", nullptr));
            if (full) {
                objects::ensureLoaded(full);
                bloodBarTops[self] = static_cast<float>(y) - static_cast<float>(full->height()) * floatProperty(self, "BloodScale") * floatProperty(self, "HudScale");
            }
            vm::Call(self, hookedFunction(stack)).obj(canvas).i(x).i(y).runScript();
        }

        float lowestBottomMessage(UObject* self, UObject* canvas, float clipY)
        {
            UProperty* queue = self->cls->findProperty(Name("MessageQueue"));
            if (!queue || !queue->structType) {
                return 0;
            }
            UProperty* messageField = queue->structType->findProperty(Name("Message"));
            UProperty* switchField = queue->structType->findProperty(Name("Switch"));
            UProperty* textField = queue->structType->findProperty(Name("StringMessage"));
            if (!messageField || !switchField || !textField) {
                return 0;
            }
            float lowest = 0;
            for (int32_t i = 0; i < queue->arrayDim; i++) {
                uint8_t* entry = self->data + queue->offset + static_cast<size_t>(i) * queue->elementSize();
                UClass* message = cast<UClass>(*reinterpret_cast<UObject**>(entry + messageField->offset));
                if (!message || !message->defaultObject) {
                    continue;
                }
                uint8_t* fromBottom = message->defaultObject->propertyAddress(Name("bFromBottom"));
                if (!fromBottom || *reinterpret_cast<uint32_t*>(fromBottom) == 0) {
                    continue;
                }
                vm::Call length(canvas, Name("StrLen"));
                if (!length.valid()) {
                    continue;
                }
                length.s(*reinterpret_cast<std::string*>(entry + textField->offset)).f(0).f(0).run();
                float lineHeight = *reinterpret_cast<float*>(length.parameter(2));
                vm::Call offset(message->defaultObject, Name("GetOffset"));
                if (!offset.valid()) {
                    continue;
                }
                offset.i(*reinterpret_cast<int32_t*>(entry + switchField->offset)).f(lineHeight).f(clipY).run();
                lowest = std::max(lowest, *reinterpret_cast<float*>(offset.returnValue()) + lineHeight);
            }
            return lowest;
        }

        void drawMessages(UObject* self, Frame& stack, void*)
        {
            UObject* canvasObject = vm::get<UObject*>(stack);
            vm::finish(stack);
            float clipY = canvasObject ? canvas::ClipY(canvasObject) : 0.0f;
            auto top = bloodBarTops.find(self);
            if (canvasObject && top != bloodBarTops.end()) {
                float barTop = top->second;
                bloodBarTops.erase(top);
                if (barTop > 0) {
                    UObject* fonts = objectProperty(self, "MyFonts");
                    UObject* font = canvas::BigFont(canvasObject);
                    if (fonts) {
                        vm::Call bigFont(fonts, Name("GetStaticBigFont"));
                        if (bigFont.valid()) {
                            bigFont.run();
                            font = *reinterpret_cast<UObject**>(bigFont.returnValue());
                        }
                    }
                    canvas::Font(canvasObject) = font;
                    float lowest = lowestBottomMessage(self, canvasObject, clipY);
                    float limit = barTop - 4.0f * floatProperty(self, "HudScale");
                    if (lowest > limit) {
                        canvas::ClipY(canvasObject) = clipY - (lowest - limit);
                    }
                }
            }
            vm::Call(self, hookedFunction(stack)).obj(canvasObject).runScript();
            if (canvasObject) {
                canvas::ClipY(canvasObject) = clipY;
            }
        }
    }

    void registerHudHooks()
    {
        vm::registerInheritedOverride("RuneHUD", "DrawStrength", drawStrength);
        vm::registerInheritedOverride("RuneHUD", "DrawMessages", drawMessages);
    }
}
