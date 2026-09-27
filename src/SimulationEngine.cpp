#include "Macros.h"
#include "SimulationEngine.h"

SimulationEngine::SimulationEngine(std::shared_ptr<Benchmarker> benchmarker) : m_benchmarker(benchmarker)
{
}

SimulationEngine::~SimulationEngine()
{
}

bool SimulationEngine::Init(Scene& scene)
{
	Camera& mainCamera = scene.GetCamera();
	mainCamera.SetVPMatrix();

	const float& farPlane = mainCamera.FarPlane;
	std::cout << "FarPlane: " << farPlane << "\n";
	std::vector<Model>& models = scene.GetModels();
	m_perModelLodDistances.reserve(models.size());
	for (Model& model : models)
	{
		std::vector<float> lodDistances{}; // less than this but more than the smaller determines LOD
		lodDistances.resize(model.NumLODs);
		for (int LOD = 0; LOD < model.NumLODs; LOD++)
		{
			lodDistances[LOD] = pow(farPlane, (1.000f / (model.NumLODs - LOD))); // so exponentially increasing distances (^1/3, ^1/2, ^1)
			std::cout << model.Name << ": LOD " << LOD << " Max Distance = " << lodDistances[LOD] << "\n";
		}
		m_perModelLodDistances.emplace(model.Name, lodDistances);
	}

	SortIntoLODBuckets(scene);

	return true;
}

bool SimulationEngine::Update(Scene& scene)
{
	if (scene.state == Scene::RESETTING)
	{
		// Don't do anything while scene is resetting
		return true;
	}

	Camera& mainCamera = scene.GetCamera();
	mainCamera.SetVPMatrix();


	// -------------------- UPDATE POSITIONS --------------------------------


	// -------------------- SORT INTO LOD BUCKETS ----------------------------------
	SortIntoLODBuckets(scene);

	// ------------------- COLLISION CHECK ---------------------------------


	// ------------------- OBJECT MOVEMENT UPDATE --------------------------


	// ------------------- CAMERA MOVEMENT UPDATE --------------------------


	return true;
}

void SimulationEngine::SortIntoLODBuckets(Scene& scene)
{
	Camera& mainCamera = scene.GetCamera();
	const DirectX::XMFLOAT3& cameraPos = mainCamera.GetTransform().GetPosition();

	std::vector<Model>& models = scene.GetModels();

	for (Model& model : models)
	{
		// Categorize all instances into the LOD buckets
		// Might be worth using multithreading and/or Compute shaders here
		std::vector<std::array<float, MATRIX4X4_NUMELEMENTS>>& worldTransformsAllInstances = model.GetWorldTransformsAllInstancesOverall();

		// refill LOD buckets each time as they will constantly keep changing as the camera revolves around
		// LOD -> Instance -> TranformBuffer
		std::vector <std::vector<std::array<float, MATRIX4X4_NUMELEMENTS>>>& worldTransformsAllInstancesLODBuckets = model.GetWorldTransformsAllInstancesAllLODs();

		for (int LOD = 0; LOD < model.NumLODs; LOD++)
		{
			worldTransformsAllInstancesLODBuckets[LOD].clear();
		}

		if (model.NumLODs == 1)
		{
			std::vector<std::array<float, MATRIX4X4_NUMELEMENTS>>& worldTransformsAllInstances = model.GetWorldTransformsAllInstancesOverall();
			worldTransformsAllInstancesLODBuckets[0] = worldTransformsAllInstances;
			//std::cout << model.Name << ": Number of elements in LOD bucket " << 0 << " = " << worldTransformsAllInstancesLODBuckets[0].size() << "\n";
			continue;
		}

		for (int i = 0; i < worldTransformsAllInstances.size(); i++)
		{
			std::array<float, MATRIX4X4_NUMELEMENTS>& instanceTransformBuffer = worldTransformsAllInstances[i];
			const DirectX::XMFLOAT3 translationRow{ instanceTransformBuffer[12], instanceTransformBuffer[13], instanceTransformBuffer[14] };

			for (int LOD = 0; LOD < model.NumLODs; LOD++)
			{
				if (Utils::CalculateDistance(cameraPos, translationRow) < m_perModelLodDistances[model.Name][LOD])
				{
					worldTransformsAllInstancesLODBuckets[LOD].emplace_back(instanceTransformBuffer);
					break;
				}
			}
		}

		// print out number in each bucket
		/*for (int LOD = 0; LOD < model.NumLODs; LOD++)
		{
			std::cout << model.Name << ": Number of elements in LOD bucket " << LOD << " = " << worldTransformsAllInstancesLODBuckets[LOD].size() << "\n";
		}*/
	}
}

bool SimulationEngine::Shutdown(Scene& scene)
{
	return true;
}
