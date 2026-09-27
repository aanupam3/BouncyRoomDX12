#include "Benchmarker.h"
#include "ISimulationEngine.h"
#include "Scene.h"

#pragma once
class SimulationEngine : public ISimulationEngine
{
public:
	SimulationEngine(std::shared_ptr<Benchmarker> benchmarker = nullptr);
	~SimulationEngine();

	bool Init(Scene&) override;
	bool Update(Scene&) override;
	bool Shutdown(Scene&) override;

private:
	std::shared_ptr<Benchmarker> m_benchmarker;

	// Model -> LOD -> Factors
	std::unordered_map<std::string, std::vector<float>> m_perModelLodDistances{};

	void SortIntoLODBuckets(Scene& scene);
};

