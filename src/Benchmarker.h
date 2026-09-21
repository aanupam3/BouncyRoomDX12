#pragma once
#include "IApplication.h"
#include "Utils.h"
#include <chrono>
#include <d3d12.h>
#include <vector>

#define MEASURE_START(metricType, benchmarker) if (benchmarker) { benchmarker->StartTime(benchmarker->GeneralMetrics[metricType]->DataPerFrame[benchmarker->CurrentMeasurementFrameCount]); }

#define MEASURE_STOP(metricType, benchmarker) if (benchmarker) { benchmarker->StopTime(benchmarker->GeneralMetrics[metricType]->DataPerFrame[benchmarker->CurrentMeasurementFrameCount]); }

#define MEASURE_START_MODEL(modelName, metricType, benchmarker) if (benchmarker) { benchmarker->StartTime(benchmarker->PerModelMetrics[modelName][metricType]->DataPerFrame[benchmarker->CurrentMeasurementFrameCount]); }

#define MEASURE_STOP_MODEL(modelName, metricType, benchmarker) if (benchmarker) { benchmarker->StopTime(benchmarker->PerModelMetrics[modelName][metricType]->DataPerFrame[benchmarker->CurrentMeasurementFrameCount]); }

class Benchmarker
{
public:
	Benchmarker() = default;
	Benchmarker(int stabilizationFrameCount, int measurementFrameCount);
	bool CreateCommandAllocatorAndList(ComPtr<ID3D12Device>& device, int numAllocators);
	~Benchmarker() = default;

	void Reset();
	void Report();

	static enum MetricType
	{
		CPU_TOTAL_FRAME_TIME = 0,
		CPU_APPLICATION_UPDATE_TIME,
		CPU_SIMULATION_UPDATE_TIME,
		CPU_RENDER_TIME,
		CPU_WAIT_FOR_PREVIOUS_FRAME_TIME,
		CPU_WAIT_FOR_ALL_DRAWCOMMANDLISTS_RECORDING_TIME,
		CPU_PER_MODEL_WAIT_FOR_DRAWEVENT_TIME,
		PRESENT_TIME,
		GPU_TOTAL_FRAME_TIME,
		GPU_NUM_DRAW_CALLS,
		GPU_ALL_MODELS_DRAW_TIME,
		GPU_PER_MODEL_DRAW_TIME,
		GPU_PER_MODEL_PIPELINE_STATS,
		GPU_PER_MODEL_IA_PRIMITIVES,
		GPU_PER_MODEL_IA_VERTICES,
		GPU_PER_MODEL_VS_INVOCATIONS,
		GPU_PER_MODEL_CINVOCATIONS,
		GPU_PER_MODEL_CPRIMITIVES,
		GPU_PER_MODEL_PS_INVOCATIONS
	};

	struct BaseMetric
	{
		std::string Name{};
		std::vector<double> DataPerFrame{};

		double Median{};
		double P95{};
		double P99{};

		BaseMetric(std::string name) : Name(name)
		{
		}

		virtual ~BaseMetric() = default;
	};

	struct GpuMetric : BaseMetric
	{
		ComPtr<ID3D12QueryHeap> QueryHeap{};
		ComPtr<ID3D12Resource> QueryResource{};

		GpuMetric(std::string name) : BaseMetric(name)
		{
		}

		~GpuMetric() = default;
	};

	using GeneralMetricsMap = std::unordered_map<MetricType, std::unique_ptr<BaseMetric>>;
	using PerModelMetricMapsMap = std::unordered_map<std::string, std::unordered_map<MetricType, std::unique_ptr<BaseMetric>>>;

	GeneralMetricsMap GeneralMetrics{};
	PerModelMetricMapsMap PerModelMetrics{};

	int TotalWarmupFramesCount{};
	int TotalMeasurementFramesCount{};
	int CurrentWarmupFrameCount = 0;
	int CurrentMeasurementFrameCount = 0;
	int TotalObjects = 0;;

	UINT64 GpuTimestampFrequency{};

	bool IsFirstRender{};

	std::vector<ComPtr<ID3D12CommandAllocator>> CommandAllocators{};
	std::vector<ComPtr<ID3D12GraphicsCommandList>> CommandLists{};

	//GpuMetric* totalGpuFrameTimeCounter

		// --------------- Static functions -------------------------------------------------------

		// Gets and stores the current time since epoch in milliseconds, into the passed metric
	static void StartTime(double& metric) { metric = Utils::GetCurrentTimeMs(); }

	// Calculates and stores the time duration for the metric, in the metric
	static void StopTime(double& metric) {
		metric = Utils::GetCurrentTimeMs() - metric;
	}


private:

	void CalculateSteadyStateMetrics();
	void ResolveMetric(BaseMetric& metric);
	void ResetMetric(BaseMetric& metric);
};


/*struct LoadingMetrics
{
	double InitTime;
	double LoadTimeToFirstRenderedFrame;
	double GlTFParsingTime;
	double GPUResourceCreationPlusUploadTime;
	double ShaderCompilationTime;
} LoadingMetricsData{};*/