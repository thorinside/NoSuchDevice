#include "plugin.hpp"
#include "PanelStyle.hpp"

struct TrigGate : Module
{
	enum ParamId
	{
		PARAMS_LEN
	};
	enum InputId
	{
		START_INPUT,
		STOP_INPUT,
		INPUTS_LEN
	};
	enum OutputId
	{
		GATE_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId
	{
		START_LIGHT,
		STOP_LIGHT,
		GATE_LIGHT,
		LIGHTS_LEN
	};

	bool gateOn = false;

	dsp::SchmittTrigger startTrigger;
	bool startTriggerState, prevStartTriggerState;

	dsp::SchmittTrigger stopTrigger;
	bool stopTriggerState, prevStopTriggerState;

	TrigGate()
	{
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		configInput(START_INPUT, "Start");
		configInput(STOP_INPUT, "Stop");
		configOutput(GATE_OUTPUT, "Gate");
	}

	void process(const ProcessArgs &args) override
	{
		float startTriggerInput = inputs[START_INPUT].getVoltage();
		float stopTriggerInput = inputs[STOP_INPUT].getVoltage();

		startTrigger.process(rescale(startTriggerInput, 0.1f, 2.0f, 0.f, 1.f), 0.f, 1.f);
		prevStartTriggerState = startTriggerState;
		startTriggerState = startTrigger.isHigh();

		stopTrigger.process(rescale(stopTriggerInput, 0.1f, 2.0f, 0.f, 1.f), 0.f, 1.f);
		prevStopTriggerState = stopTriggerState;
		stopTriggerState = stopTrigger.isHigh();

		if (!prevStartTriggerState && startTriggerState && !gateOn)
		{
			gateOn = true;
			outputs[GATE_OUTPUT].setVoltage(10.0f);
		}
		else if (!prevStopTriggerState && stopTriggerState && gateOn)
		{
			gateOn = false;
			outputs[GATE_OUTPUT].setVoltage(0.0f);
		}

		lights[START_LIGHT].setSmoothBrightness(startTriggerInput / 10.0f, args.sampleTime);
		lights[STOP_LIGHT].setSmoothBrightness(stopTriggerInput / 10.0f, args.sampleTime);
		lights[GATE_LIGHT].setSmoothBrightness(gateOn ? 1.0f : 0.0f, args.sampleTime);
	}
};

struct TrigGateWidget : ModuleWidget
{
	TrigGateWidget(TrigGate *module)
	{
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, panelStyle::panel("TrigGate.svg"))));

		addChild(createWidget<panelStyle::Screw>(Vec(0, 0)));
		addChild(createWidget<panelStyle::Screw>(Vec(box.size.x - RACK_GRID_WIDTH, 0)));
		addChild(createWidget<panelStyle::Screw>(Vec(0, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<panelStyle::Screw>(Vec(box.size.x - RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

		addInput(createInputCentered<panelStyle::Port>(mm2px(Vec(7.62, 24.672)), module, TrigGate::START_INPUT));
		addInput(createInputCentered<panelStyle::Port>(mm2px(Vec(7.62, 37.353)), module, TrigGate::STOP_INPUT));

		addOutput(createOutputCentered<panelStyle::Port>(mm2px(Vec(7.62, 109.232)), module, TrigGate::GATE_OUTPUT));

		addChild(createLightCentered<panelStyle::Indicator>(mm2px(Vec(7.62, 18.525)), module, TrigGate::START_LIGHT));
		addChild(createLightCentered<panelStyle::Indicator>(mm2px(Vec(7.62, 31.095)), module, TrigGate::STOP_LIGHT));
		addChild(createLightCentered<panelStyle::Indicator>(mm2px(Vec(7.62, 101.862)), module, TrigGate::GATE_LIGHT));
	}
};

Model *modelTrigGate = createModel<TrigGate, TrigGateWidget>("TrigGate");