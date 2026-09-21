#include "Benchmarker.h"
#include "Macros.h"
#include "Scene.h"
#include <algorithm>


Benchmarker::Benchmarker(int stabilizationFrameCount, int measurementFrameCount)
{
	TotalWarmupFramesCount = stabilizationFrameCount;
	TotalMeasurementFramesCount = measurementFrameCount;

	GeneralMetrics.reserve(15); // hardcoding for now with some room for extra
	GeneralMetrics.try_emplace(CPU_TOTAL_FRAME_TIME, std::make_unique<BaseMetric>("CpuTotalFrameTime"));
	GeneralMetrics.try_emplace(GPU_TOTAL_FRAME_TIME, std::make_unique<GpuMetric>("GpuTotalFrameTime"));
	GeneralMetrics.try_emplace(PRESENT_TIME, std::make_unique<BaseMetric>("PresentTime"));
	GeneralMetrics.try_emplace(CPU_APPLICATION_UPDATE_TIME, std::make_unique<BaseMetric>("ApplicationUpdateTime"));
	GeneralMetrics.try_emplace(CPU_SIMULATION_UPDATE_TIME, std::make_unique<BaseMetric>("SimulationUpdateTime"));
	GeneralMetrics.try_emplace(CPU_RENDER_TIME, std::make_unique<BaseMetric>("CpuRenderTime"));
	GeneralMetrics.try_emplace(CPU_WAIT_FOR_PREVIOUS_FRAME_TIME, std::make_unique<BaseMetric>("WaitForPreviousFrameTime"));
	GeneralMetrics.try_emplace(CPU_WAIT_FOR_ALL_DRAWCOMMANDLISTS_RECORDING_TIME, std::make_unique<BaseMetric>("WaitForAllDrawCommandListRecordingFrameTime"));
	GeneralMetrics.try_emplace(GPU_ALL_MODELS_DRAW_TIME, std::make_unique<GpuMetric>("GpuAllModelsDrawTime"));
	GeneralMetrics.try_emplace(GPU_NUM_DRAW_CALLS, std::make_unique<GpuMetric>("NumDrawCalls"));

	for (auto& [metricType, metric] : GeneralMetrics)
	{
		// +1 just in case there's an off by 1 error somewhere
		metric->DataPerFrame.reserve(TotalMeasurementFramesCount + 1);
	}

	Reset();
}

bool Benchmarker::CreateCommandAllocatorAndList(ComPtr<ID3D12Device>& device, int numAllocators)
{
	HRESULT hr;

	CommandAllocators.resize(numAllocators);
	// Need as many as frame buffer count since we can't reset while one is executing, and there will be
	// multiple executing simultaneously as we attempt to fill the backbuffers while the front is scanning out
	for (int i = 0; i < numAllocators; i++)
	{

		hr = device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
			IID_PPV_ARGS(CommandAllocators[i].GetAddressOf()));

		PROMPTFAILHR(hr, "Failed to Create Benchmarker Command Allocator\n");
	}

	int numCommandLists = 2;
	CommandLists.resize(numCommandLists);
	for (int i = 0; i < numCommandLists; i++)
	{
		hr = device->CreateCommandList(
			0, D3D12_COMMAND_LIST_TYPE_DIRECT, CommandAllocators[0].Get(), NULL, IID_PPV_ARGS(CommandLists[i].GetAddressOf()));

		PROMPTFAILHR(hr, "Failed to create Benchmarker command list at index: " + std::to_string(i));

		CommandLists[i]->Close();
	}

	return true;
}

void Benchmarker::Reset()
{
	CurrentWarmupFrameCount = 0;
	CurrentMeasurementFrameCount = 0;

	for (auto& [metricType, metric] : GeneralMetrics)
	{
		ResetMetric(*metric);
	}

	for (auto& [modelName, dataMap] : PerModelMetrics)
	{
		for (auto& [metricType, metric] : dataMap)
		{
			ResetMetric(*metric);
		}
	}
}


void Benchmarker::CalculateSteadyStateMetrics()
{
	for (auto& [metricType, metric] : GeneralMetrics)
	{
		ResolveMetric(*metric);
	}

	for (auto& [modelName, dataMap] : PerModelMetrics)
	{
		for (auto& [metricType, metric] : dataMap)
		{
			ResolveMetric(*metric);
		}

	}
}

void Benchmarker::ResolveMetric(BaseMetric& metric)
{
	const std::size_t measuredFrameCount = metric.DataPerFrame.size();
	const std::size_t middle = measuredFrameCount / 2;
	const std::size_t p95Index = static_cast<std::size_t>(std::ceil(0.95 * measuredFrameCount)) - 1;
	const std::size_t p99Index = static_cast<std::size_t>(std::ceil(0.99 * measuredFrameCount)) - 1;

	std::sort(metric.DataPerFrame.begin(), metric.DataPerFrame.end());
	metric.Median = measuredFrameCount % 2 == 0
		? (metric.DataPerFrame[middle - 1] + metric.DataPerFrame[middle]) / 2.0
		: metric.DataPerFrame[middle];
	metric.P95 = metric.DataPerFrame[p95Index];
	metric.P99 = metric.DataPerFrame[p99Index];
}

void Benchmarker::ResetMetric(BaseMetric& metric)
{
	metric.Median = -1;
	metric.P95 = -1;
	metric.P99 = -1;
	metric.DataPerFrame.clear();
	metric.DataPerFrame.resize(TotalMeasurementFramesCount);
}

void Benchmarker::Report()
{
	//std::cout << "\n----------- Loading GeneralMetrics --------------\n";
	//std::cout << "Init Duration: " << LoadingMetricsData.InitTime / 1000.0 << "s \n";
	//std::cout << "Time till first frame rendered: " << LoadingMetricsData.LoadTimeToFirstRenderedFrame / 1000.0 << "s \n";
	//std::cout << "Steady State GeneralMetrics\n";

	CalculateSteadyStateMetrics();
	std::cout << "================================= Measurement Data =================================================\n";
	std::cout << "Total frames measured: " << TotalMeasurementFramesCount << "\n";
	std::cout << "Num Total Instances: " << TotalObjects << "\n";

	std::cout << "### General Metrics Table" << "\n";
	std::cout << "| BaseMetric | Median | P95 | P99 |\n";
	std::cout << "| --- | --- | --- | --- |\n";

	for (const auto& [metricType, metric] : GeneralMetrics)
	{
		std::cout << "| " << metric->Name << "| " << metric->Median << "| " << metric->P95 << "| " << metric->P99 << "\n";
	}

	std::cout << "### Per Model Metrics Tables" << "\n";
	for (const auto& [modelName, dataMap] : PerModelMetrics)
	{
		std::cout << "#### Model: " << modelName << "\n";
		std::cout << "| BaseMetric | Median | P95 | P99 |\n";
		std::cout << "|  --- | --- | --- | --- |\n";
		for (const auto& [metricType, metric] : dataMap)
		{
			if (metricType == GPU_PER_MODEL_PIPELINE_STATS) { continue; } // pipeline stats data is broken down into smaller metrics

			std::cout << "| " << metric->Name << "| " << metric->Median << "| " << metric->P95 << "| " << metric->P99 << "\n";
		}
	}
}
