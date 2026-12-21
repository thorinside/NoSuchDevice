// Headless Mac regression test. From the worktree with RACK_DIR exported:
// make build/src/Beau.cpp.o
// c++ -std=c++17 -O2 -ffp-contract=off -I"$RACK_DIR/include" -I"$RACK_DIR/dep/include" -Ibuild/beau_gen -Ivendor/beau/nt -Ivendor/beau/experiments/cello/student tests/beau_gate.cpp -L"$RACK_DIR" -lRack -o build/beau_gate
// DYLD_LIBRARY_PATH="$RACK_DIR" build/beau_gate
#include "../src/Beau.cpp"
#include <cassert>
#include <cstdio>

Plugin* pluginInstance = nullptr;

namespace {
struct Rig : BeauModule {
	ProcessArgs args{};
	Rig(int channels = 1, float rate = 48000.f) {
		args.sampleRate = rate;
		args.sampleTime = 1.f / rate;
		inputs[INPUT_GATE].channels = inputs[INPUT_TURN].channels = channels;
		outputs[OUTPUT_A].channels = 1;
		params[PARAM_STROKE_TYPE].setValue(0.f);
		params[PARAM_STROKE].setValue(350.f);
	}
	void gate(int ch, bool high) { inputs[INPUT_GATE].setVoltage(high ? 10.f : 0.f, ch); }
	void cv(int ch, bool high) { inputs[INPUT_TURN].setVoltage(high ? 10.f : 0.f, ch); }
	void button(bool high) { params[PARAM_TURN].setValue(high); }
	float run(int samples = 1) {
		float peak = 0.f;
		while (samples--) {
			process(args);
			++args.frame;
			for (int c = 0; c < outputs[OUTPUT_A].getChannels(); ++c) {
				float v = outputs[OUTPUT_A].getVoltage(c);
				assert(std::isfinite(v) && std::abs(v) <= 5.f);
				peak = std::max(peak, std::abs(v));
			}
		}
		return peak;
	}
	void check(int ch, int dir, int events = 1) {
		if (voices[ch].voice.dir != dir || voices[ch].voice.event != events)
			std::fprintf(stderr, "frame %lld channel %d: expected dir/event %d/%d, got %d/%d\n",
			             (long long)args.frame, ch, dir, events, voices[ch].voice.dir, voices[ch].voice.event);
		assert(voices[ch].voice.dir == dir);
		assert(voices[ch].voice.event == events);
		assert(bowLevel[ch].load() * dir > 0.f);
	}
};

void polyphony() {
	Rig r(3);
	int dir[] = {-1, -1, -1};
	for (int i = 0; i < 4; ++i) {
		for (int c : {2, 0, 1}) {
			r.gate(c, true);
			r.cv(c, true); // multed Gate/TURN
			r.run(500);
			dir[c] *= -1;
			for (int j = 0; j < 3; ++j)
				if (r.voices[j].gateHigh) r.check(j, dir[j]);
			r.cv(c, false);
		}
		if (i != 3) {
			for (int c = 0; c < 3; ++c) {
				r.gate(c, false);
				r.run(50);
				r.check(c, dir[c]);
			}
			if (i == 1) {
				r.run(96000);
				for (int c = 0; c < 3; ++c) assert(r.voices[c].sleeping);
			}
		}
	}
	r.run(); // rearm the last multed CV
	r.cv(1, true);
	r.run();
	r.check(0, -1); r.check(1, 1, 2); r.check(2, -1);
	r.gate(1, false);
	r.cv(2, true);
	r.button(true);
	r.run();
	r.check(0, 1, 2); r.check(1, 1, 2); r.check(2, 1, 2);
	r.run(80);
	r.gate(1, true);
	r.run(500);
	r.check(1, -1);
	r.run(120000); // past both the Stroke time and Gate sustain wrap
	r.check(0, 1, 2); r.check(1, -1); r.check(2, 1, 2);
}

void audioTest(float rate) {
	Rig r(1, rate);
	r.gate(0, true);
	assert(r.run(12000) > .001f);
	r.check(0, 1);
	r.gate(0, false);
	r.cv(0, true);
	assert(r.run(200) > .001f);
	r.check(0, 1);
	r.run(96000);
	assert(r.voices[0].sleeping && r.bowLevel[0].load() == 0.f);
	r.gate(0, true);
	assert(r.run(12000) > .001f);
	r.check(0, -1);
	r.button(true);
	r.run(2);
	r.check(0, 1, 2);
	r.gate(0, false);
	r.run(2);
	r.gate(0, true);
	r.run(1000);
	r.check(0, -1);
}

void releaseTail() {
	Rig reference, triggered;
	for (Rig* r : {&reference, &triggered}) {
		r->params[Rig::PARAM_BODY].setValue(2.f);
		r->gate(0, true);
		r->run(12000);
		r->button(true);
		r->run(6000);
		r->check(0, -1, 2);
		r->button(false);
		r->run();
		r->gate(0, false);
	}
	triggered.cv(0, true);
	triggered.button(true);
	for (int i = 0; i < 12000; ++i) {
		reference.run();
		triggered.run();
		assert(reference.outputs[Rig::OUTPUT_A].getVoltage() == triggered.outputs[Rig::OUTPUT_A].getVoltage());
		if (i < 1900) triggered.check(0, -1, 2);
	}
	triggered.run(240000);
	assert(triggered.voices[0].sleeping);
	triggered.gate(0, true);
	triggered.run();
	triggered.check(0, 1);
}

void resets() {
	Rig r(2);
	for (bool poly : {true, false}) {
		r.polyOutput.store(poly);
		r.gate(1, true); r.run(500); r.check(1, 1);
		r.gate(1, false); r.run();
		r.inputs[Rig::INPUT_GATE].channels = 1; r.run();
		r.inputs[Rig::INPUT_GATE].channels = 2;
		r.gate(1, true); r.run(); r.check(1, 1);
		r.gate(1, false); r.run();
		r.panic(); r.run();
		assert(r.bowLevel[1].load() == 0.f);
		r.gate(1, true); r.run(); r.check(1, 1);
		r.gate(1, false); r.run();
		r.onReset({});
		r.params[Rig::PARAM_STROKE_TYPE].setValue(0.f);
		r.gate(1, true); r.run(); r.check(1, 1);
	}
}

void stroke() {
	Rig r;
	r.params[Rig::PARAM_STROKE_TYPE].setValue(1.f);
	r.gate(0, true);
	r.run(16800); r.check(0, 1);
	r.run(); r.check(0, -1, 2);
	r.run(16799);
	r.button(true); r.cv(0, true); r.run(); r.check(0, 1, 3);
	r.button(false); r.cv(0, false); r.run(100);
	r.cv(0, true); r.run(); r.check(0, -1, 4);
	r.button(true); r.run(); r.check(0, 1, 5);
	r.gate(0, false); r.run();
	r.gate(0, true); r.run(500); r.check(0, 1);
}
} // namespace

int main() {
	// Rack's parameter reset uses APP->engine even without a UI.
	rack::Context context;
	rack::contextSet(&context);
	context.engine = new rack::engine::Engine;
	polyphony();
	for (float rate : {44100.f, 48000.f, 96000.f}) audioTest(rate);
	releaseTail();
	resets();
	stroke();
	std::puts("BEAU Gate and Stroke regressions passed");
}
