// Offline SDK test: load each old binary in its own process, then verify the combined one.
#include <rack.hpp>
#include <plugin.hpp>
#include <cassert>
#include <dlfcn.h>
#include <memory>
#include <string>

using namespace rack;
int main(int argc, char** argv) {
	assert(argc == 4);
	const bool verify = std::string(argv[3]) == "verify";
	assert(verify || std::string(argv[3]) == "fixture");
	Context context;
	contextSet(&context);
	context.engine = new engine::Engine;
	std::string dir = argv[1];
	auto handle = dlopen((dir + "/plugin.dylib").c_str(), RTLD_NOW | RTLD_LOCAL);
	assert(handle);
	auto load = reinterpret_cast<void(*)(Plugin*)>(dlsym(handle, "init"));
	assert(load);
	Plugin p;
	auto manifest = json_load_file((dir + "/plugin.json").c_str(), 0, nullptr);
	assert(manifest);
	p.fromJson(manifest);
	load(&p);
	p.modulesFromJson(json_object_get(manifest, "modules"));
	json_decref(manifest);
	plugin::plugins.push_back(&p);
	if (verify) {
		assert(p.slug == "NoSuchDevice" && p.models.size() == 5);
		assert(!plugin::getModelFallback("NoSuchDevice-Hyperplane", "Hyperplane"));
		for (auto name : {"TrigGate", "DivTrig", "Corrupter", "BEAU", "Hyperplane"})
			assert(plugin::getModel(p.slug, name));
	}
	auto modules = json_array();
	for (auto model : p.models) {
		std::unique_ptr<engine::Module> m(model->createModule());
		auto path = std::string(argv[2]) + "/" + model->slug + ".json";
		auto topology = json_pack("[iii]", int(m->params.size()), int(m->inputs.size()), int(m->outputs.size()));
		if (!verify) {
			m->id = 123;
			for (auto q : m->paramQuantities)
				if (q && q->isBounded()) q->setScaledValue(0.67f);
			if (model->slug == "Hyperplane") {
				auto data = json_pack("{s:i}", "mode", 2);
				m->dataFromJson(data);
				json_decref(data);
			}
			auto fixture = json_pack("{s:o,s:o}", "module", m->toJson(), "counts", topology);
			assert(!json_dump_file(fixture, path.c_str(), JSON_INDENT(2)));
			json_decref(fixture);
			continue;
		}
		auto fixture = json_load_file(path.c_str(), 0, nullptr);
		assert(fixture && json_equal(topology, json_object_get(fixture, "counts")));
		json_decref(topology);
		auto state = json_object_get(fixture, "module");
		if (model->slug == "Hyperplane") {
			assert(std::string(json_string_value(json_object_get(state, "plugin"))) == "NoSuchDevice-Hyperplane");
			json_object_set_new(state, "plugin", json_string(p.slug.c_str()));
		}
		m->fromJson(state);
		auto saved = m->toJson();
		// The host writes the current plugin version on save.
		json_object_del(state, "version");
		json_object_del(saved, "version");
		assert(json_equal(state, saved));
		printf("%s: topology and state match\n", model->slug.c_str());
		json_decref(saved);
		json_object_set_new(state, "id", json_integer(json_array_size(modules) + 1));
		json_array_append(modules, state);
		json_decref(fixture);
	}
	if (verify) {
		// BEAU out 0 -> Hyperplane in 0 -> Corrupter in 0.
		auto patch = json_loads(R"({"version":"2.6.0","cables":[
			{"id":10,"outputModuleId":4,"outputId":0,"inputModuleId":5,"inputId":0},
			{"id":11,"outputModuleId":5,"outputId":0,"inputModuleId":3,"inputId":0}
		]})", 0, nullptr);
		json_object_set(patch, "modules", modules);
		context.engine->fromJson(patch);
		assert(context.engine->getModuleIds().size() == 5);
		auto hp = context.engine->getModule(5);
		assert(hp && hp->model->slug == "Hyperplane");
		auto in = context.engine->getCable(10);
		auto out = context.engine->getCable(11);
		assert(in && in->inputModule == hp && in->outputModule->model->slug == "BEAU");
		assert(out && out->outputModule == hp && out->inputModule->model->slug == "Corrupter");
		puts("Engine restored five modules and both cables");
		context.engine->clear();
		json_decref(patch);
	}
	json_decref(modules);
	plugin::plugins.pop_back();
}
