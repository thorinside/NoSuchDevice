// Original vector widgets except for Rack's standard silver screws.
#include "Hyperplane.hpp"
#include "panel_layout.h"
using namespace rack;
namespace {
const NVGcolor purple = nvgRGB(50, 30, 67);
const NVGcolor green = nvgRGB(204, 236, 67);
const NVGcolor cream = nvgRGB(243, 240, 223);
Vec at(double x, double y) { return mm2px(Vec(x + hyperplane::panel::xMargin, y)); }
float px(float mm) { return mm2px(Vec(mm, 0)).x; }
void circle(NVGcontext* vg, float x, float y, float radius, NVGcolor color)
{
    nvgBeginPath(vg); nvgCircle(vg, x, y, radius); nvgFillColor(vg, color); nvgFill(vg);
}
struct Panel : widget::Widget {
    Panel() { box.size = mm2px(Vec(50.8f, 128.5f)); }
    void draw(const DrawArgs& args) override {
        auto vg = args.vg;
        nvgBeginPath(vg); nvgRect(vg, 0, 0, box.size.x, box.size.y);
        nvgFillColor(vg, purple); nvgFill(vg);
        nvgStrokeWidth(vg, px(0.15f)); nvgStrokeColor(vg, nvgRGBA(204,236,67,70));
        for(int i = -3; i < 15; ++i) {
            const float x = i * 4.2f;
            nvgBeginPath(vg); nvgMoveTo(vg, px(x), 0);
            nvgBezierTo(vg, px(x+24), px(45), px(x-27), px(80), px(x+5), px(128.5f));
            nvgStroke(vg);
        }
        nvgBeginPath(vg); nvgRect(vg, 0, px(70.8f), box.size.x, px(37.7f));
        nvgFillColor(vg, green); nvgFill(vg);
        if(APP && APP->window && APP->window->uiFont) {
            nvgFontFaceId(vg, APP->window->uiFont->handle);
            auto text = [&](const char* title, float x, float y, float size, NVGcolor color = cream, bool left = false) {
                const auto p = at(x, y);
                nvgFontSize(vg, px(size)); nvgTextAlign(vg, (left ? NVG_ALIGN_LEFT : NVG_ALIGN_CENTER) | NVG_ALIGN_BASELINE);
                nvgFillColor(vg, color); nvgText(vg, p.x, p.y, title, nullptr);
            };
            // Fixed text and vector positions follow the same D physical labels.
            text("HYPERPLANE", 25.25f, 10.4f, 3.8f);
            text("FOLD / DRIVE", 13, 14.6f, 1.8f); text("MODEL", 37.5f, 14.6f, 1.8f);
            text("BIAS", 13, 38.6f, 1.8f); text("MIX", 37.5f, 38.6f, 1.8f);
            text("MODE", 13, 59, 1.5f);
            text("FOLD", 31.6f, 61.35f, 1.6f, cream, true); text("SATURATE", 31.6f, 64.55f, 1.6f, cream, true);
            text("DISTORT", 31.6f, 67.75f, 1.6f, cream, true);
            text("FOLD / DRIVE CV", 13, 72.7f, 1.7f, purple);
            text("MODEL CV", 37.5f, 72.7f, 1.7f, purple);
            text("BIAS CV", 13, 85.1f, 1.7f, purple); text("MIX CV", 37.5f, 85.1f, 1.7f, purple);
            text("L IN", 13, 98.1f, 1.7f, purple); text("R IN", 37.5f, 98.1f, 1.7f, purple);
            text("L OUT", 13, 111.1f, 1.7f); text("R OUT", 37.5f, 111.1f, 1.7f);
            text("NO SUCH DEVICE", 25.25f, 125.2f, 2.2f);
        }
        const NVGcolor colors[] = {nvgRGB(85,185,255), nvgRGB(255,139,50), nvgRGB(255,69,64)};
        for(int i = 0; i < 3; ++i) {
            const auto p = at(30.2f, 60.8f+3.2f*i);
            circle(vg, p.x, p.y, px(0.55f), colors[i]);
        }
        for(const auto& knob : hyperplane::panel::knobs) {
            const auto p = at(knob.x, knob.y);
            nvgBeginPath(vg); nvgArc(vg, p.x, p.y, px(9.4f), 0.75f*M_PI, 2.25f*M_PI, NVG_CW);
            nvgStrokeColor(vg, cream); nvgStrokeWidth(vg, px(0.25f)); nvgStroke(vg);
        }
    }
};
struct HyperplaneKnob : app::Knob {
    HyperplaneKnob() {
        box.size = mm2px(Vec(16,16));
        minAngle = -0.75f*M_PI; maxAngle = 0.75f*M_PI;
        smooth = false; // Shared DSP owns all control smoothing.
    }
    void draw(const DrawArgs& args) override {
        auto vg = args.vg; const Vec c = box.size.div(2);
        circle(vg, c.x, c.y, c.x, nvgRGB(120,103,137));
        circle(vg, c.x, c.y, c.x-px(0.3f), nvgRGB(21,20,26));
        circle(vg, c.x, c.y, c.x-px(1.0f), nvgRGB(28,25,34));
        const auto q = getParamQuantity();
        const float value = q ? q->getScaledValue() : 0.5f;
        const float angle = minAngle + value*(maxAngle-minAngle);
        nvgSave(vg); nvgTranslate(vg, c.x, c.y); nvgRotate(vg, angle);
        nvgBeginPath(vg); nvgMoveTo(vg, 0, -px(6.7f)); nvgLineTo(vg, 0, -px(3.7f));
        nvgStrokeColor(vg, green); nvgStrokeWidth(vg, px(0.6f)); nvgStroke(vg); nvgRestore(vg);
    }
};
struct HyperplanePort : app::PortWidget {
    HyperplanePort() { box.size = mm2px(Vec(7.8f,7.8f)); }
    void draw(const DrawArgs& args) override {
        const Vec c = box.size.div(2);
        circle(args.vg,c.x,c.y,c.x,nvgRGB(98,93,100));
        circle(args.vg,c.x,c.y,c.x-px(0.3f),nvgRGB(182,180,176));
        circle(args.vg,c.x,c.y,px(2.9f),nvgRGB(217,214,203));
        circle(args.vg,c.x,c.y,px(2.1f),nvgRGB(36,33,41));
        circle(args.vg,c.x,c.y,px(1.3f),nvgRGB(8,9,10));
        app::PortWidget::draw(args);
    }
};
struct ModeButton : app::Switch {
    ModeButton() { momentary = true; box.size = mm2px(Vec(9,9)); }
    void draw(const DrawArgs& args) override {
        const Vec c = box.size.div(2); const auto q = getParamQuantity();
        circle(args.vg,c.x,c.y,c.x,nvgRGB(182,180,176));
        circle(args.vg,c.x,c.y,px(4),nvgRGB(231,226,213));
        circle(args.vg,c.x,c.y,px(q && q->getValue() > 0.5f ? 3.5f : 3.75f),nvgRGB(23,21,28));
    }
};
struct ModeLight : app::ModuleLightWidget {
    ModeLight() {
        box.size = mm2px(Vec(5,5));
        bgColor = nvgRGB(90,78,103); borderColor = nvgRGB(202,223,246);
        addBaseColor(nvgRGB(255,69,64)); addBaseColor(nvgRGB(0,255,0)); addBaseColor(nvgRGB(85,185,255));
    }
};
struct HyperplaneWidget : app::ModuleWidget {
    explicit HyperplaneWidget(Hyperplane* module) {
        setModule(module); setPanel(new Panel);
        for(const auto& mount : hyperplane::panel::mounts) {
            addChild(createWidgetCentered<ScrewSilver>(at(mount.x, mount.y)));
        }
        for(int i = 0; i < 4; ++i) {
            const auto p = hyperplane::panel::knobs[i];
            addParam(createParamCentered<HyperplaneKnob>(at(p.x,p.y),module,i));
        }
        addParam(createParamCentered<ModeButton>(at(13,64),module,Hyperplane::MODE));
        addChild(createLightCentered<ModeLight>(at(25.25f,64),module,Hyperplane::RED));
        for(int i = 0; i < 6; ++i) {
            const auto p = hyperplane::panel::jacks[i];
            addInput(createInputCentered<HyperplanePort>(at(p.x,p.y),module,i));
        }
        for(int i = 0; i < 2; ++i) {
            const auto p = hyperplane::panel::jacks[i+6];
            addOutput(createOutputCentered<HyperplanePort>(at(p.x,p.y),module,i));
        }
    }
};
}
Model* modelHyperplane = createModel<Hyperplane, HyperplaneWidget>("Hyperplane");
