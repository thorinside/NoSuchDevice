#pragma once
#include <rack.hpp>


using namespace rack;

// Declare the Plugin, defined in plugin.cpp
extern Plugin* pluginInstance;

extern Model* modelTrigGate;
extern Model* modelDivTrig;
extern Model* modelCorrupter;
#ifndef METAMODULE
extern Model* modelBEAU;
extern Model* modelHyperplane;
#endif