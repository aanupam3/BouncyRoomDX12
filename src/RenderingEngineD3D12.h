#include "Benchmarker.h"
#include "d3dx12.h"
#include "IRenderingEngine.h"
#include "Scene.h"
#include "wincodec.h"
#include <chrono>
#include <d3d12.h>
#include <D3Dcompiler.h>
#include <DirectXMath.h>
#include <dxgi1_4.h>
#include <dxgidebug.h>
#include <pix3.h>
#include <thread>
#include <wrl.h>

using Microsoft::WRL::ComPtr;

#pragma once
class RenderingEngineD3D12 : public IRenderingEngine
{
public:
	RenderingEngineD3D12(
		RenderWindow& renderWindow,
		std::shared_ptr<Benchmarker> benchmarker = nullptr,
		GraphicsAPI graphicsAPI = GraphicsAPI::Direct3D12);

	bool Init(Scene&) override;
	bool Render(Scene&) override;
	bool Shutdown(Scene&) override;

	GraphicsAPI GetRenderingEngineType() { return m_graphicsAPI; };

private:
	std::shared_ptr<Benchmarker> m_benchmarker;
	RenderWindow& m_renderWindow;
	GraphicsAPI& m_graphicsAPI; // currently only supports D3D12

	size_t m_descriptorHandleIncrementSizeCBVSRVUAV{};

	bool CreateBufferResource(ComPtr<ID3D12Resource>& bufferResource, size_t bufferSize);
	bool CreateCommandQueue();
	bool CreateDepthStencilBuffer();
	bool CreateDevice();
	bool CreateCommonCommandAllocators();
	bool CreateCommonCommandLists(int num);
	bool ResetSceneForInstances(Scene& scene);
	bool CreateFactory();
	bool CreateFences();
	bool CreatePipelineStatsQueryHeapAndResource(Benchmarker::GpuMetric& gpuMetric);
	bool CreateRTVAndDescriptorHeap();
	bool CreateSwapChain();
	bool CreateTextureResource(Texture& texture);
	bool CreateTimestampQueryHeapAndResource(Benchmarker::GpuMetric& gpuMetric, int numElements = 2);
	void CreateViewport();
	bool Reset();
	int SelectModelLOD(DirectX::XMFLOAT3& cameraPosition, Model& model);
	bool UploadBuffer(ID3D12Resource* bufferResource, byte* bufferData, size_t bufferSize);
	bool DrawModelInstances(Scene&, Model&);
	bool UploadSceneData(Scene& scene);
	bool UploadTexture(Texture& texture, bool useWriteToSubResource = true);
	bool WaitForPreviousFrame();

	std::vector<ID3D12CommandList*> m_allCommandLists{};
	std::vector<std::thread> m_threads{};
	int m_currentBackbufferIndex{};// current render target view we are on
	const static int kFrameBufferCount = 8;
	const static int kNumCommonCommandLists = 2;

	int m_drawCompleteCounter{ 0 };

	std::vector<ComPtr<ID3D12CommandAllocator>> m_commonCommandAllocators{};
	std::vector<ComPtr<ID3D12GraphicsCommandList>> m_commonCommandLists{};
	ComPtr<ID3D12CommandQueue> m_commandQueue{};
	ComPtr<ID3D12Resource> m_depthStencilBuffer{};
	ComPtr<ID3D12DescriptorHeap> m_depthStencilDescriptorHeap{};
	ComPtr<ID3D12Device> m_device{};
	ComPtr<IDXGIFactory4> m_dxgiFactory{};
	ComPtr<ID3D12Resource> m_renderTargets[kFrameBufferCount]{};
	ComPtr<ID3D12DescriptorHeap> m_rtvDescriptorHeap{};
	ComPtr<IDXGISwapChain3> m_swapChain{};

	UINT m_rtvDescriptorSize{};
	D3D12_VIEWPORT m_viewport{};
	D3D12_RECT m_scissorRect{};

	ComPtr<ID3D12Fence1> m_fencesGPU[kFrameBufferCount];
	int m_fenceValuesCPU[kFrameBufferCount]{};
	HANDLE WINAPI m_fenceEvent{};
};

