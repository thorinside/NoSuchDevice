#pragma once
#include "plugin.hpp"

namespace panelStyle {
// Keep the original assets and recognized hardware widgets for MetaModule.
#ifdef METAMODULE
inline std::string panel(const char* file) { return std::string("res/") + file; }
using Port = PJ301MPort;
using Large = RoundBigBlackKnob;
using Accent = RoundBigBlackKnob;
using Medium = RoundBlackKnob;
using Trim = Trimpot;
using Button = VCVButton;
using Indicator = MediumLight<BlueLight>;
using Screw = ScrewBlack;
#else
inline std::string panel(const char* file) { return std::string("res/rack/") + file; }
using Indicator = MediumLight<GreenLight>;
using Screw = ScrewSilver;

inline float px(float mm) { return mm2px(Vec(mm, 0)).x; }
inline NVGcolor lime() { return nvgRGB(0xcc, 0xec, 0x43); }
inline void disc(NVGcontext* vg, Vec c, float r, NVGcolor color) {
	nvgBeginPath(vg);
	nvgCircle(vg, c.x, c.y, r);
	nvgFillColor(vg, color);
	nvgFill(vg);
}

// Paint only: retain stock hit boxes, sweep, smoothing and switch gestures.
template <class Base, int Diameter, bool Highlight = false>
struct Dial : Base {
	void draw(const widget::Widget::DrawArgs& args) override {
		auto* vg = args.vg;
		const Vec c = this->box.size.div(2.f);
		const float r = px(Diameter * 0.005f);
		disc(vg, c, r, Highlight ? lime() : nvgRGB(0x78, 0x67, 0x89));
		disc(vg, c, r - px(0.32f), nvgRGB(0x15, 0x14, 0x1a));
		disc(vg, c, r * 0.84f, nvgRGB(0x1c, 0x19, 0x22));
		auto* pq = this->getParamQuantity();
		const float value = pq ? pq->getScaledValue() : 0.5f;
		nvgSave(vg);
		nvgTranslate(vg, c.x, c.y);
		nvgRotate(vg, this->minAngle + value * (this->maxAngle - this->minAngle));
		nvgBeginPath(vg);
		nvgMoveTo(vg, 0, -r * 0.35f);
		nvgLineTo(vg, 0, -r * 0.86f);
		nvgStrokeColor(vg, lime());
		nvgStrokeWidth(vg, px(0.62f));
		nvgLineCap(vg, NVG_ROUND);
		nvgStroke(vg);
		nvgRestore(vg);
	}
};
using Large = Dial<RoundBigBlackKnob, 1219>;
using Accent = Dial<RoundBigBlackKnob, 1219, true>;
using Medium = Dial<RoundBlackKnob, 960>;
using Trim = Dial<Trimpot, 600>;

struct Port : PJ301MPort {
	Port() {
		// PortWidget::draw traverses children. Suppress the stock SVG, not the port lights.
		fb->hide();
	}

	void draw(const DrawArgs& args) override {
		const Vec c = box.size.div(2.f);
		// DivTrig's outputs are on a 7.596 mm pitch.
		disc(args.vg, c, px(3.74f), nvgRGB(0x58, 0x53, 0x5d));
		disc(args.vg, c, px(3.49f), nvgRGB(0xb6, 0xb4, 0xb0));
		disc(args.vg, c, px(2.90f), nvgRGB(0xd9, 0xd6, 0xcb));
		disc(args.vg, c, px(2.05f), nvgRGB(0x24, 0x21, 0x29));
		disc(args.vg, c, px(1.30f), nvgRGB(0x08, 0x09, 0x0a));
		app::PortWidget::draw(args);
	}
};

struct Button : VCVButton {
	void draw(const DrawArgs& args) override {
		const Vec c = box.size.div(2.f);
		auto* pq = getParamQuantity();
		const bool down = pq && pq->getValue() >= 0.5f;
		disc(args.vg, c, c.x, nvgRGB(0xb6, 0xb4, 0xb0));
		disc(args.vg, c, px(2.56f), nvgRGB(0xe7, 0xe2, 0xd5));
		disc(args.vg, c, px(down ? 2.11f : 2.30f), lime());
		disc(args.vg, c, px(down ? 1.89f : 2.08f), down ? nvgRGB(0x32, 0x1e, 0x43) : nvgRGB(0x17, 0x15, 0x1c));
	}
};
#endif
} // namespace panelStyle
