#include "Macros.h"
#include "RenderingEngineD3D12.h"

//void PixBeginEventCustom(PIX_COLOR pixColor, std::string name)
//{
//#if PIX_ENABLED 1
//	PIXBeginEvent(pixColor, name);
//#endif
//}
//
//void PixEndEventCustom()
//{
//#if PIX_ENABLED 1
//	PIXEndEvent();
//#endif
//}


RenderingEngineD3D12::RenderingEngineD3D12(RenderWindow& renderWindow, std::shared_ptr<Benchmarker> benchmarker, GraphicsAPI graphicsAPI)
	: m_renderWindow(renderWindow), m_benchmarker(benchmarker), m_graphicsAPI(graphicsAPI)
{
}

bool RenderingEngineD3D12::Init(Scene& scene)
{
	HRESULT hr;
	CHECK_FAIL(CreateFactory(), "Failed to Create Factory");
	CHECK_FAIL(CreateDevice(), "Failed to CreateDevice"); // needs factory
	CHECK_FAIL(CreateCommandQueue(), "Failed to CreateCommandQueue"); // needs m_device
	CHECK_FAIL(CreateCommonCommandAllocators(), "Failed to CreateCommonCommandAllocators");
	CHECK_FAIL(CreateCommonCommandLists(kNumCommonCommandLists), "Failed to CreateCommonCommandLists");
	CHECK_FAIL(CreateSwapChain(), "Failed to CreateSwapChain"); // needs factory and m_device and command queue
	CHECK_FAIL(CreateRTVAndDescriptorHeap(), "Failed to CreateRTVAndDescriptorHeap"); // needs m_device and swapchain
	CHECK_FAIL(CreateDepthStencilBuffer(), "Failed to CreateDepthStencilBuffer"); // needs m_device
	CHECK_FAIL(CreateFences(), "Failed to CreateFences"); // needs m_device

	CreateViewport();

	//CommandLists and CommandAllocators are now the responsiblity of Models

	std::vector<Model>& models = scene.GetModels();

	if (m_benchmarker)
	{
		m_commandQueue->GetTimestampFrequency(&m_benchmarker->GpuTimestampFrequency);
		std::cout << "GPU Frequency: " << m_benchmarker->GpuTimestampFrequency << "\n";

		m_benchmarker->PerModelMetrics.reserve(models.size());

		// Set up GpuMetric query heaps and resources
		for (auto& [metricType, metric] : m_benchmarker->GeneralMetrics)
		{
			metric->DataPerFrame.resize(m_benchmarker->TotalMeasurementFramesCount);
			if (Benchmarker::GpuMetric* gpuMetric = dynamic_cast<Benchmarker::GpuMetric*>(metric.get()))
			{
				if (metricType == Benchmarker::GPU_ALL_MODELS_DRAW_TIME || metricType == Benchmarker::GPU_TOTAL_FRAME_TIME)
				{
					CreateTimestampQueryHeapAndResource(*gpuMetric, kFrameBufferCount * 2);
				}
				else
				{
					CreateTimestampQueryHeapAndResource(*gpuMetric, 2);
				}
			}
		}

		m_benchmarker->CreateCommandAllocatorAndList(m_device, kFrameBufferCount);
	}

	// Uploading all resources for base models. These are shared by each model of a given model
	Camera& camera = scene.GetCamera();
	CHECK_FAIL(CreateBufferResource(camera.VPMatrixResource, ALIGN_256(MATRIX4X4_NUMELEMENTS * sizeof(float))), "Failed to create VP Matrix Resource");
	CHECK_FAIL(UploadBuffer(camera.VPMatrixResource.Get(), reinterpret_cast<byte*> (camera.GetVPMatrixBuffer().data()), MATRIX4X4_NUMELEMENTS * sizeof(float)), "Failed to uplpoad camera VP buffer");

	for (Model& model : models)
	{
		model.CreateCommandAllocators(m_device, kFrameBufferCount);
		model.CreateCommandLists(m_device);
		/*for (ComPtr<ID3D12CommandAllocator>& commandAllocator : model.GetCommandAllocator)
		{
			commandAllocator->Reset();
		}*/

		if (m_benchmarker)
		{
			m_benchmarker->PerModelMetrics.try_emplace(
				model.Name,
				Benchmarker::GeneralMetricsMap{}
			);

			Benchmarker::GeneralMetricsMap& modelMetrics = m_benchmarker->PerModelMetrics[model.Name];

			// hardcoding reserved number of metrics per model for now
			modelMetrics.reserve(11);
			modelMetrics.try_emplace(
				Benchmarker::CPU_PER_MODEL_WAIT_FOR_DRAWEVENT_TIME,
				std::make_unique<Benchmarker::BaseMetric>("CpuWaitForDrawEventTime")
			);
			modelMetrics.try_emplace(
				Benchmarker::GPU_PER_MODEL_DRAW_TIME,
				std::make_unique<Benchmarker::GpuMetric>("GpuDrawTime")
			);
			modelMetrics.try_emplace(
				Benchmarker::GPU_PER_MODEL_PIPELINE_STATS,
				std::make_unique<Benchmarker::GpuMetric>("PipelineStats")
			);
			modelMetrics.try_emplace(
				Benchmarker::GPU_PER_MODEL_IA_PRIMITIVES,
				std::make_unique<Benchmarker::BaseMetric>("PrimitivesReadByInputAssembler")
			);
			modelMetrics.try_emplace(
				Benchmarker::GPU_PER_MODEL_IA_VERTICES,
				std::make_unique<Benchmarker::BaseMetric>("VerticesReadByInputAssembler")
			);
			modelMetrics.try_emplace(
				Benchmarker::GPU_PER_MODEL_VS_INVOCATIONS,
				std::make_unique<Benchmarker::BaseMetric>("VertexShaderInvocations")
			);
			modelMetrics.try_emplace(
				Benchmarker::GPU_PER_MODEL_CINVOCATIONS,
				std::make_unique<Benchmarker::BaseMetric>("PrimitivesSentToRasterizer")
			);
			modelMetrics.try_emplace(
				Benchmarker::GPU_PER_MODEL_CPRIMITIVES,
				std::make_unique<Benchmarker::BaseMetric>("PrimitivesRendered")
			);
			modelMetrics.try_emplace(
				Benchmarker::GPU_PER_MODEL_PS_INVOCATIONS,
				std::make_unique<Benchmarker::BaseMetric>("PixelShaderPrimitives")
			);

			for (auto& [metricType, metric] : modelMetrics)
			{
				metric->DataPerFrame.resize(m_benchmarker->TotalMeasurementFramesCount);
			}

			Benchmarker::BaseMetric* gpuPerModelDrawTimeBaseMetric = modelMetrics[Benchmarker::GPU_PER_MODEL_DRAW_TIME].get();
			Benchmarker::GpuMetric* gpuPerModelDrawTime = dynamic_cast<Benchmarker::GpuMetric*>(gpuPerModelDrawTimeBaseMetric);
			CreateTimestampQueryHeapAndResource(*gpuPerModelDrawTime);

			Benchmarker::BaseMetric* gpuPerModelPipelineStatsBaseMetric = modelMetrics[Benchmarker::GPU_PER_MODEL_PIPELINE_STATS].get();
			Benchmarker::GpuMetric* gpuPerModelPipelineStats = dynamic_cast<Benchmarker::GpuMetric*>(gpuPerModelPipelineStatsBaseMetric);
			CreatePipelineStatsQueryHeapAndResource(*gpuPerModelPipelineStats);
		}

		//m_worldTransformsAllInstancesResourcePerLOD
		for (int LOD = 0; LOD < model.NumLODs; LOD++)
		{
			std::vector<byte>& modelBinData = model.GetBinData(LOD);
			ComPtr<ID3D12Resource>& modelBinResource = model.GetBinResource(LOD);
			CHECK_FAIL(CreateBufferResource(modelBinResource, modelBinData.size()), "Failed to CreateBufferResource for ModelBin, Model: " + model.Name);
			CHECK_FAIL(UploadBuffer(modelBinResource.Get(), modelBinData.data(), modelBinData.size()), "Failed to UploadBuffer for ModelBin, Model: " + model.Name);

			// Create the resource to store root node transform data for all instances contiguously (used by shader later when formulating the wvp)
			// Uploading only in Init() since instances are not moving
			ComPtr<ID3D12Resource>& modelWorldTransformsAllInstancesResource = model.GetWorldTransformsAllInstancesResourceAtLOD(LOD);
			std::vector<std::array<float, MATRIX4X4_NUMELEMENTS>>& modelWorldTransformsAllInstancesAtLOD = model.GetWorldTransformsAllInstancesAtLOD(LOD);
			CHECK_FAIL(CreateBufferResource(modelWorldTransformsAllInstancesResource, ALIGN_256(model.NumInstances * MATRIX4X4_NUMELEMENTS * sizeof(float))), "Failed to CreateBufferResource for m_worldTransformsAllInstancesResourcePerLOD, Model: " + model.Name);
			UploadBuffer(modelWorldTransformsAllInstancesResource.Get(),
				reinterpret_cast<byte*>(modelWorldTransformsAllInstancesAtLOD.data()),
				modelWorldTransformsAllInstancesAtLOD.size() * MATRIX4X4_NUMELEMENTS * sizeof(float)
			);
		}

		std::vector<Mesh>& modelMeshes = model.GetMeshes();
		std::vector<Node>& modelNodes = model.GetNodesModelSpace();
		for (UINT meshIndex = 0; meshIndex < modelMeshes.size(); meshIndex++)
		{
			Mesh& mesh = modelMeshes[meshIndex];
			Node& meshNode = modelNodes[mesh.NodeIndex];

			std::cout << "Setting up GPU resources for model " << model.Name << " mesh: " << mesh.Name << "\n";

			// These need the model binary's address so that the buffer view's location can be assigned
			// that's why we set them here instead of in the Model constructor
			model.SetMeshVertexBufferViews(meshIndex);
			model.SetMeshIndexBufferView(meshIndex);

			for (int i = 0; i < mesh.Primitives.size(); i++)
			{
				MeshPrimitive& meshPrimitive = mesh.Primitives[i];
				std::vector<Texture>& meshPrimitiveTextures = meshPrimitive.Textures;
				// This is redundant if there are multiple mesh primitives per mesh since they would all share a common node
				CHECK_FAIL(CreateBufferResource(meshPrimitive.MeshPrimitiveModelSpaceTransformBufferResource, ALIGN_256(MATRIX4X4_NUMELEMENTS * sizeof(float))), "Failed to Create buffer for MeshPrimitiveModelSpaceTransformBufferResource, Model: " + model.Name + ", MeshIndex: " + std::to_string(i));
				CHECK_FAIL(UploadBuffer(
					meshPrimitive.MeshPrimitiveModelSpaceTransformBufferResource.Get(),
					reinterpret_cast<byte*>(meshNode.NodeTransform.GetTransformMatrixArray().data()),
					MATRIX4X4_NUMELEMENTS * sizeof(float)
				), "Failed to Upload buffer for MeshPrimitiveModelSpaceTransformBufferResource, Model: " + model.Name + ", MeshIndex: " + std::to_string(i)); // Currently parts of a model are not moving w.r.t each other, so we assume these are constant by uploading them once in Init() 

				// Upload the color factors data
				CHECK_FAIL(CreateBufferResource(meshPrimitive.ColorFactorsResource, ALIGN_256(sizeof(ColorFactors))), "Failed to create color factors resource, Model: " + model.Name + ", MeshIndex: " + std::to_string(i));
				CHECK_FAIL(UploadBuffer(
					meshPrimitive.ColorFactorsResource.Get(),
					reinterpret_cast<byte*>(&meshPrimitive.ColorFactorsData),
					sizeof(ColorFactors)), "");

				// Create Descriptor Heap -----------------------------------------------------------------
				D3D12_DESCRIPTOR_HEAP_DESC primitiveShaderVisibleDescriptor_HeapDesc{};
				primitiveShaderVisibleDescriptor_HeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
				primitiveShaderVisibleDescriptor_HeapDesc.NodeMask = 0;
				primitiveShaderVisibleDescriptor_HeapDesc.NumDescriptors = meshPrimitive.Textures.size() + 4 + model.NumLODs; // Num of textures used by this mesh + 4 (MeshPrimitiveModelSpaceTransformBufferResource, m_worldTransformsAllInstancesResourcePerLOD, VPMatrixTransformBuffer, ColorFactorsData 
				primitiveShaderVisibleDescriptor_HeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
				m_device->CreateDescriptorHeap(
					&primitiveShaderVisibleDescriptor_HeapDesc,
					IID_PPV_ARGS(meshPrimitive.PrimitiveShaderVisibleDescriptorHeap.GetAddressOf())
				);

				// Create and Add VP Matrix Descriptor (CBV) to each DescriptorHeap ----------------------------
				D3D12_CPU_DESCRIPTOR_HANDLE descriptorHeapCPUHandle{ meshPrimitive.PrimitiveShaderVisibleDescriptorHeap.Get()->GetCPUDescriptorHandleForHeapStart() };
				D3D12_CONSTANT_BUFFER_VIEW_DESC vpMatrixConstantBufferViewDesc{};
				vpMatrixConstantBufferViewDesc.BufferLocation = scene.GetCamera().VPMatrixResource->GetGPUVirtualAddress();
				vpMatrixConstantBufferViewDesc.SizeInBytes = ALIGN_256(MATRIX4X4_NUMELEMENTS * sizeof(float));
				m_device->CreateConstantBufferView(&vpMatrixConstantBufferViewDesc, descriptorHeapCPUHandle);

				// Set CBV for ModelMatrix ------------------------------------------------------------------------------------------
				descriptorHeapCPUHandle.ptr += m_descriptorHandleIncrementSizeCBVSRVUAV;
				D3D12_CONSTANT_BUFFER_VIEW_DESC modelMatrix_CBVDesc{};
				modelMatrix_CBVDesc.BufferLocation = meshPrimitive.MeshPrimitiveModelSpaceTransformBufferResource.Get()->GetGPUVirtualAddress();
				modelMatrix_CBVDesc.SizeInBytes = ALIGN_256(MATRIX4X4_NUMELEMENTS * sizeof(float));
				m_device->CreateConstantBufferView(&modelMatrix_CBVDesc, descriptorHeapCPUHandle);

				// Set CBV for ColorFactorsData --------------------------------------------------------------------------------------------------
				descriptorHeapCPUHandle.ptr += m_descriptorHandleIncrementSizeCBVSRVUAV;
				D3D12_CONSTANT_BUFFER_VIEW_DESC colorFactorsCBVDesc{};
				colorFactorsCBVDesc.BufferLocation = meshPrimitive.ColorFactorsResource.Get()->GetGPUVirtualAddress();
				colorFactorsCBVDesc.SizeInBytes = ALIGN_256(sizeof(ColorFactors));
				m_device->CreateConstantBufferView(&colorFactorsCBVDesc, descriptorHeapCPUHandle);

				// SRV for m_worldTransformsAllInstancesPerLOD ---------------------------------------------------------------------------------------
				for (int LOD = 0; LOD < model.NumLODs; LOD++)
				{
					ComPtr<ID3D12Resource>& modelWorldTransformsAllInstancesResource = model.GetWorldTransformsAllInstancesResourceAtLOD(LOD);
					std::vector<std::array<float, MATRIX4X4_NUMELEMENTS>>& modelWorldTransformsAllInstances = model.GetWorldTransformsAllInstancesAtLOD(LOD);

					descriptorHeapCPUHandle.ptr += m_descriptorHandleIncrementSizeCBVSRVUAV;
					D3D12_BUFFER_SRV worldRootTransformBuffersAllInstances_BufferSRV{};
					worldRootTransformBuffersAllInstances_BufferSRV.FirstElement = 0;
					worldRootTransformBuffersAllInstances_BufferSRV.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
					worldRootTransformBuffersAllInstances_BufferSRV.NumElements = model.NumInstances; // theoretical maximum for each LOD is all the objects
					worldRootTransformBuffersAllInstances_BufferSRV.StructureByteStride = MATRIX4X4_NUMELEMENTS * sizeof(float);

					D3D12_SHADER_RESOURCE_VIEW_DESC worldRootTransformBuffersAllInstances_SRVDesc{};
					worldRootTransformBuffersAllInstances_SRVDesc.Buffer = worldRootTransformBuffersAllInstances_BufferSRV;
					worldRootTransformBuffersAllInstances_SRVDesc.Format = DXGI_FORMAT_UNKNOWN;
					worldRootTransformBuffersAllInstances_SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
					worldRootTransformBuffersAllInstances_SRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;

					m_device->CreateShaderResourceView(
						modelWorldTransformsAllInstancesResource.Get(),
						&worldRootTransformBuffersAllInstances_SRVDesc,
						descriptorHeapCPUHandle
					);
				}

				// Create, Upload, and SRVs for textures ------------------------------------------------------------------------------------------------------------------------
				std::vector<Texture>& textures = meshPrimitive.Textures;
				for (Texture& texture : textures)
				{
					CHECK_FAIL(CreateTextureResource(texture), "Failed to CreateTextureResource, Model: " + model.Name + ", texture: " + std::to_string(texture.Type));
					CHECK_FAIL(UploadTexture(texture), "Failed to UploadTexture, Model: " + model.Name + ", texture: " + std::to_string(texture.Type));

					descriptorHeapCPUHandle.ptr += m_descriptorHandleIncrementSizeCBVSRVUAV;

					D3D12_TEX2D_SRV tex_Tex2DSRV{};
					tex_Tex2DSRV.MipLevels = 1;

					D3D12_SHADER_RESOURCE_VIEW_DESC tex_SRVDesc{};
					tex_SRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
					tex_SRVDesc.Texture2D = tex_Tex2DSRV;
					tex_SRVDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
					tex_SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;

					m_device->CreateShaderResourceView(texture.GPUResource.Get(), &tex_SRVDesc, descriptorHeapCPUHandle);
				}

				CHECK_FAIL(model.CreateRootSignature(meshPrimitive, m_device), "Failed to CreateRootSignature for Mesh Primitive, Model: " + model.Name + ", MeshIndex: " + std::to_string(i));
				CHECK_FAIL(model.CreatePipelineStateObject(meshPrimitive, meshPrimitive.RootSignature, m_device), "Failed to CreatePipelineStateObject for  Mesh Primitive, Model: " + model.Name + ", MeshIndex: " + std::to_string(i));
			}
		}


	}

	m_allCommandLists.reserve(models.size() + kNumCommonCommandLists);

	m_threads.reserve(models.size());
	m_threads.clear();
	for (Model& model : models)
	{
		m_threads.emplace_back(std::thread(&RenderingEngineD3D12::DrawModelInstances, this, std::ref(scene), std::ref(model)));
	}

	std::cout << "\n========== Engine Initialized ==============\n";

	return true;
}

// Assumes no new models added, no new cameras added/changed. Only changes are in the number of instances of existing models
bool RenderingEngineD3D12::ResetSceneForInstances(Scene& scene)
{
	std::vector<Model>& models = scene.GetModels();
	for (Model& model : models)
	{
		for (int LOD = 0; LOD < model.NumLODs; LOD++)
		{
			ComPtr<ID3D12Resource>& modelWorldTransformsAllInstancesResource = model.GetWorldTransformsAllInstancesResourceAtLOD(LOD);
			std::vector<std::array<float, MATRIX4X4_NUMELEMENTS>>& modelWorldTransformsAllInstances = model.GetWorldTransformsAllInstancesAtLOD(LOD);

			// Reset the resource to be used again with new numbers of elements
			modelWorldTransformsAllInstancesResource.Reset();
			CHECK_FAIL(CreateBufferResource(modelWorldTransformsAllInstancesResource, ALIGN_256(model.NumInstances * MATRIX4X4_NUMELEMENTS * sizeof(float))), "Failed to CreateBufferResource for m_worldTransformsAllInstancesResourcePerLOD, Model: " + model.Name);
			UploadBuffer(modelWorldTransformsAllInstancesResource.Get(),
				reinterpret_cast<byte*>(modelWorldTransformsAllInstances.data()),
				modelWorldTransformsAllInstances.size() * MATRIX4X4_NUMELEMENTS * sizeof(float)
			);
		}

		std::vector<Mesh>& modelMeshes = model.GetMeshes();
		std::vector<Node>& modelNodes = model.GetNodesModelSpace();
		for (UINT meshIndex = 0; meshIndex < modelMeshes.size(); meshIndex++)
		{
			Mesh& mesh = modelMeshes[meshIndex];
			Node& meshNode = modelNodes[mesh.NodeIndex];

			//std::cout << "Setting up new instances for " << model.Name << " mesh: " << mesh.Name << "\n";

			for (int i = 0; i < mesh.Primitives.size(); i++)
			{
				MeshPrimitive& meshPrimitive = mesh.Primitives[i];

				D3D12_CPU_DESCRIPTOR_HANDLE descriptorHeapCPUHandle{ meshPrimitive.PrimitiveShaderVisibleDescriptorHeap.Get()->GetCPUDescriptorHandleForHeapStart() };
				descriptorHeapCPUHandle.ptr += m_descriptorHandleIncrementSizeCBVSRVUAV * 3; // since 3 CBVs

				for (int LOD = 0; LOD < model.NumLODs; LOD++)
				{
					ComPtr<ID3D12Resource>& modelWorldTransformsAllInstancesResource = model.GetWorldTransformsAllInstancesResourceAtLOD(LOD);
					std::vector<std::array<float, MATRIX4X4_NUMELEMENTS>>& modelWorldTransformsAllInstances = model.GetWorldTransformsAllInstancesAtLOD(LOD);

					// We can re-use the existing descriptor heap since the number of descriptors in the heap isn't changing

					// Create and Add VP Matrix Descriptor (CBV) to each DescriptorHeap ----------------------------

					// Camera, ModelMatrix CBVs and Texture SRVs do not change since they are tied to the model, only the instance descriptor heap changes

					// SRV for m_worldTransformsAllInstancesPerLOD ---------------------------------------------------------------------------------------

					D3D12_BUFFER_SRV worldRootTransformBuffersAllInstances_BufferSRV{};
					worldRootTransformBuffersAllInstances_BufferSRV.FirstElement = 0;
					worldRootTransformBuffersAllInstances_BufferSRV.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
					worldRootTransformBuffersAllInstances_BufferSRV.NumElements = model.NumInstances;
					worldRootTransformBuffersAllInstances_BufferSRV.StructureByteStride = MATRIX4X4_NUMELEMENTS * sizeof(float);

					D3D12_SHADER_RESOURCE_VIEW_DESC worldRootTransformBuffersAllInstances_SRVDesc{};
					worldRootTransformBuffersAllInstances_SRVDesc.Buffer = worldRootTransformBuffersAllInstances_BufferSRV;
					worldRootTransformBuffersAllInstances_SRVDesc.Format = DXGI_FORMAT_UNKNOWN;
					worldRootTransformBuffersAllInstances_SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
					worldRootTransformBuffersAllInstances_SRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;

					m_device->CreateShaderResourceView(
						modelWorldTransformsAllInstancesResource.Get(),
						&worldRootTransformBuffersAllInstances_SRVDesc,
						descriptorHeapCPUHandle
					);

					descriptorHeapCPUHandle.ptr += m_descriptorHandleIncrementSizeCBVSRVUAV;

					// Should not need to change root signature since number of descriptor tables/root params and layout is same
					// CHECK_FAIL(model.CreateRootSignature(meshPrimitive, m_device), "Failed to CreateRootSignature for Mesh Primitive, Model: " + model.Name + ", MeshIndex: " + std::to_string(i));
					// CHECK_FAIL(model.CreatePipelineStateObject(meshPrimitive, meshPrimitive.RootSignature, m_device), "Failed to CreatePipelineStateObject for  Mesh Primitive, Model: " + model.Name + ", MeshIndex: " + std::to_string(i));
				}
			}
		}
	}
}

bool RenderingEngineD3D12::CreateFactory()
{
	HRESULT hr;

	hr = CreateDXGIFactory1(IID_PPV_ARGS(&m_dxgiFactory));

	PROMPTFAILHR(hr, "Create DXGI Factory failed");

	return true;
}


bool RenderingEngineD3D12::CreateDevice()
{
	HRESULT hr{};

#ifdef _DEBUG
	ComPtr<ID3D12Debug> debugController;
	if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(debugController.GetAddressOf()))))
	{
		debugController->EnableDebugLayer();
		std::cout << "Debug Controller active\n";
	}
#endif

	// find the right adapter by checking to see if we can create a m_device with it
	IDXGIAdapter1* adapter;
	UINT adapterId = 0;
	bool adapterFound = false;
	while (m_dxgiFactory->EnumAdapters1(adapterId, &adapter) != DXGI_ERROR_NOT_FOUND)
	{
		DXGI_ADAPTER_DESC1 dxgiAdapterDesc{};
		hr = adapter->GetDesc1(&dxgiAdapterDesc);
		if (FAILED(hr))
		{
			std::string fullMsg = "Failed to get DXGI Adapter Desc" + Utils::HrToAString(hr);
			MessageBoxA(0, fullMsg.c_str(), "Error", MB_OK);

			adapterId++;
			continue;
		}

		if (dxgiAdapterDesc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
		{
			adapterId++;
			continue;
		}

		// use the adapter to try and create a m_device
		hr = D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), NULL);
		if (SUCCEEDED(hr))
		{
			adapterFound = true;
			break;
		}

		adapterId++;
	}

	if (adapterFound)
	{
		D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(m_device.GetAddressOf()));
		m_descriptorHandleIncrementSizeCBVSRVUAV = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		return true;
	}
	else
	{
		std::cout << "ERROR: Failed to find suitable adapter to create device";
		return false;
	}
}

bool RenderingEngineD3D12::CreateCommonCommandAllocators()
{
	HRESULT hr;
	m_commonCommandAllocators.resize(kFrameBufferCount);
	// Need as many as frame buffer count since we can't reset while one is executing, and there will be
	// multiple executing simultaneously as we attempt to fill the backbuffers while the front is scanning out
	for (int i = 0; i < kFrameBufferCount; i++)
	{
		hr = m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
			IID_PPV_ARGS(m_commonCommandAllocators[i].GetAddressOf()));

		PROMPTFAILHR(hr, "Failed to Create Command Allocator at index " + std::to_string(i));
	}

	return true;
}

bool RenderingEngineD3D12::CreateCommonCommandLists(int num)
{
	HRESULT hr;
	m_commonCommandLists.resize(num);
	for (int i = 0; i < num; i++)
	{
		hr = m_device->CreateCommandList(
			0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_commonCommandAllocators[0].Get(), NULL, IID_PPV_ARGS(m_commonCommandLists[i].GetAddressOf()));

		PROMPTFAILHR(hr, "Failed to create command list");

		m_commonCommandLists[i]->Close();
	}

	return true;
}

bool RenderingEngineD3D12::CreateCommandQueue()
{
	HRESULT hr;
	D3D12_COMMAND_QUEUE_DESC commandQueueDesc{};
	commandQueueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
	commandQueueDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
	commandQueueDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
	commandQueueDesc.NodeMask = 0;

	hr = m_device->CreateCommandQueue(&commandQueueDesc, IID_PPV_ARGS(m_commandQueue.GetAddressOf()));

	PROMPTFAILHR(hr, "Failed to create direct command queue with error ");

	return true;
}

bool RenderingEngineD3D12::CreateSwapChain()
{
	HRESULT hr;
	DXGI_SWAP_CHAIN_DESC1 swapChainDesc = {};
	swapChainDesc.BufferCount = kFrameBufferCount;
	swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	swapChainDesc.Height = m_renderWindow.Height;
	swapChainDesc.Width = m_renderWindow.Width;
	swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; // flip is faster as it avoids an extra copy with DWM
	swapChainDesc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
	swapChainDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	swapChainDesc.Scaling = DXGI_SCALING_NONE;
	swapChainDesc.SampleDesc = { 1, 0 }; // minimum 1 needed for sampling the back buffer


	//DXGI_MODE_DESC backBufferDesc = {};
	//backBufferDesc.Width = m_renderWindow.Width; // 0 defaults to window size
	//backBufferDesc.Height = m_renderWindow.Height;  // 0 defaults to window size
	//backBufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	/*swapChainDesc.BufferDesc = backBufferDesc;*/

	DXGI_SWAP_CHAIN_FULLSCREEN_DESC fullScreenDesc{};

	IDXGISwapChain1* tempSwapChain{};
	hr = m_dxgiFactory->CreateSwapChainForHwnd(m_commandQueue.Get(), m_renderWindow.WindowHandle, &swapChainDesc, NULL, NULL, &tempSwapChain);

	PROMPTFAILHR(hr, "Failed to create swap chain");

	m_swapChain = static_cast<IDXGISwapChain3*>(tempSwapChain);
	m_currentBackbufferIndex = m_swapChain->GetCurrentBackBufferIndex();

	return true;
}

bool RenderingEngineD3D12::CreateRTVAndDescriptorHeap()
{
	HRESULT hr;

	D3D12_DESCRIPTOR_HEAP_DESC rtvDescriptorHeapDesc;
	rtvDescriptorHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
	rtvDescriptorHeapDesc.NumDescriptors = kFrameBufferCount; // one render target for each back buffer
	rtvDescriptorHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
	rtvDescriptorHeapDesc.NodeMask = 0;

	hr = m_device->CreateDescriptorHeap(&rtvDescriptorHeapDesc, IID_PPV_ARGS(m_rtvDescriptorHeap.GetAddressOf()));

	PROMPTFAILHR(hr, "Failed to Create RTV Descriptor Heap with error ");

	m_rtvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

	// Why can't I use pointer math to get the handle of the first descriptor from the heap pointer itself?
	// The heap contains metadata about the heap, so you don't know where the descriptor begins
	// The heap owns descriptor storage; the runtime maps that storage to 
	// CPU/GPU-visible address spaces and hands you opaque handles when you ask.
	CD3DX12_CPU_DESCRIPTOR_HANDLE rtvDescriptorHandle{ m_rtvDescriptorHeap->GetCPUDescriptorHandleForHeapStart() };

	for (int i = 0; i < kFrameBufferCount; i++)
	{
		// Get the swap chain buffer locations
		hr = m_swapChain->GetBuffer(i, IID_PPV_ARGS(m_renderTargets[i].GetAddressOf()));

		{
			const std::string msg = "Failed to Get swap chain buffer " + std::to_string(i);
			PROMPTFAILHR(hr, msg.c_str());
		}

		// Assign the rtv descriptor handle to the swap chain buffers
		m_device->CreateRenderTargetView(m_renderTargets[i].Get(), nullptr, rtvDescriptorHandle);

		rtvDescriptorHandle.Offset(1, m_rtvDescriptorSize);
	}
	return true;
}

bool RenderingEngineD3D12::CreateDepthStencilBuffer()
{
	HRESULT hr;

	D3D12_HEAP_PROPERTIES dsBufferProperties{ D3D12_HEAP_TYPE_DEFAULT };

	D3D12_RESOURCE_DESC dsBufferResourceDesc
		= CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_D32_FLOAT, m_renderWindow.Width, m_renderWindow.Height, 1, 0, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
	/*dsBufferResourceDesc.Alignment = 0;
	dsBufferResourceDesc.DepthOrArraySize = 1;
	dsBufferResourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
	dsBufferResourceDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
	dsBufferResourceDesc.Format = DXGI_FORMAT_D32_FLOAT;
	dsBufferResourceDesc.Height = Height;
	dsBufferResourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
	dsBufferResourceDesc.MipLevels = 1;
	dsBufferResourceDesc.SampleDesc = { 1, 0 };
	dsBufferResourceDesc.Width = Width;*/

	D3D12_CLEAR_VALUE dsClearValue{};
	dsClearValue.DepthStencil.Depth = 1.0f;
	dsClearValue.DepthStencil.Stencil = 0;
	dsClearValue.Format = DXGI_FORMAT_D32_FLOAT;

	hr = m_device->CreateCommittedResource(
		&dsBufferProperties,
		D3D12_HEAP_FLAG_NONE,
		&dsBufferResourceDesc,
		D3D12_RESOURCE_STATE_DEPTH_WRITE,
		&dsClearValue,
		IID_PPV_ARGS(&m_depthStencilBuffer));

	PROMPTFAILHR(hr, "Failed to create Depth Stencil Buffer Resource. ");

	D3D12_DESCRIPTOR_HEAP_DESC dsBufferDescriptorHeapDesc{};
	dsBufferDescriptorHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
	dsBufferDescriptorHeapDesc.NumDescriptors = 1;
	dsBufferDescriptorHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;

	hr = m_device->CreateDescriptorHeap(&dsBufferDescriptorHeapDesc, IID_PPV_ARGS(m_depthStencilDescriptorHeap.GetAddressOf()));
	m_depthStencilDescriptorHeap->SetName(L"Depth Stencil Descriptor Heap");

	PROMPTFAILHR(hr, "Failed to create descriptor heap for depth stencil resource");

	D3D12_DEPTH_STENCIL_VIEW_DESC dsViewDesc{};
	dsViewDesc.Format = DXGI_FORMAT_D32_FLOAT;
	dsViewDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
	dsViewDesc.Flags = D3D12_DSV_FLAG_NONE;

	m_device->CreateDepthStencilView(m_depthStencilBuffer.Get(), &dsViewDesc, m_depthStencilDescriptorHeap->GetCPUDescriptorHandleForHeapStart());

	return true;
}

bool RenderingEngineD3D12::CreateFences()
{
	HRESULT hr;

	// Need as many fences as the frame buffer count (since single threaded)
	for (int i = 0; i < kFrameBufferCount; i++)
	{
		hr = m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(m_fencesGPU[i].GetAddressOf()));

		const std::string msg = "Failed to Create Fence for frame buffer " + std::to_string(i);
		PROMPTFAILHR(hr, msg.c_str());

		m_fenceValuesCPU[i] = 0;
	}

	m_fenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
	if (m_fenceEvent == FALSE)
	{
		return false;
	}

	return true;
}

void RenderingEngineD3D12::CreateViewport()
{
	// Fill out the Viewport
	m_viewport.TopLeftX = 0;
	m_viewport.TopLeftY = 0;
	m_viewport.Width = m_renderWindow.Width;
	m_viewport.Height = m_renderWindow.Height;
	m_viewport.MinDepth = 0.01f;
	m_viewport.MaxDepth = 1.0f;

	// Fill out a scissor rect
	m_scissorRect.left = 0;
	m_scissorRect.top = 0;
	m_scissorRect.right = m_renderWindow.Width;
	m_scissorRect.bottom = m_renderWindow.Height;
}

// Assumes buffer is n*256-byte aligned and the resource property is UPLOAD/GPU_UPLOAD
bool RenderingEngineD3D12::UploadBuffer(ID3D12Resource* bufferResource, byte* bufferData, size_t bufferSizeBytes)
{

	if (bufferSizeBytes == 0) { return true; } // nothing to copy

	void* mapped = nullptr;
	D3D12_RANGE readRange = { 0, 0 }; // CPU will not read
	HRESULT hr = bufferResource->Map(0, &readRange, &mapped);
	PROMPTFAILHR(hr, "Failed to map buffer resource");

	memcpy(mapped, bufferData, bufferSizeBytes);

	D3D12_RANGE writtenRange = { 0, bufferSizeBytes };

	bufferResource->Unmap(0, &writtenRange);

	return true;
}

bool RenderingEngineD3D12::WaitForPreviousFrame()
{
	HRESULT hr;

	m_currentBackbufferIndex = m_swapChain->GetCurrentBackBufferIndex();
	//std::cout << "Current back buffer index: " << m_currentFrameIndex << "\n";

	if (m_fencesGPU[m_currentBackbufferIndex]->GetCompletedValue() < m_fenceValuesCPU[m_currentBackbufferIndex])
	{
		hr = m_fencesGPU[m_currentBackbufferIndex]->SetEventOnCompletion(m_fenceValuesCPU[m_currentBackbufferIndex], m_fenceEvent);

		PROMPTFAILHR(hr, "Failed to set event on completion for frame index " + std::to_string(m_currentBackbufferIndex));

		hr = WaitForSingleObject(m_fenceEvent, INFINITE);

		PROMPTFAILHR(hr, "Failed to wait for fence event for frame index " + std::to_string(m_currentBackbufferIndex));
	}

	m_fenceValuesCPU[m_currentBackbufferIndex]++;

	return true;

}

int RenderingEngineD3D12::SelectModelLOD(DirectX::XMFLOAT3& cameraPosition, Model& model)
{
	return 0;
}

bool RenderingEngineD3D12::UploadSceneData(Scene& scene)
{
	// The only thing moving is the camera currently, so we only need to update the vp matrix
	Camera& camera = scene.GetCamera();
	CHECK_FAIL(UploadBuffer(camera.VPMatrixResource.Get(), reinterpret_cast<byte*>(camera.GetVPMatrixBuffer().data()), MATRIX4X4_NUMELEMENTS * sizeof(float)), "Failed to UploadBuffer for scene's VP Matrix");

	std::vector<Model>& models = scene.GetModels();
	for (Model& model : models)
	{
		std::vector<Node>& nodes = model.GetNodesModelSpace();
		std::vector<Mesh>& meshes = model.GetMeshes();

		//m_worldTransformsAllInstancesResourcePerLOD
		for (int LOD = 0; LOD < model.NumLODs; LOD++)
		{
			ComPtr<ID3D12Resource>& modelWorldTransformsAllInstancesResource = model.GetWorldTransformsAllInstancesResourceAtLOD(LOD);
			std::vector<std::array<float, MATRIX4X4_NUMELEMENTS>>& modelWorldTransformsAllInstances = model.GetWorldTransformsAllInstancesAtLOD(LOD);
			UploadBuffer(modelWorldTransformsAllInstancesResource.Get(),
				reinterpret_cast<byte*>(modelWorldTransformsAllInstances.data()),
				modelWorldTransformsAllInstances.size() * MATRIX4X4_NUMELEMENTS * sizeof(float)
			);
		}

		for (Mesh& mesh : meshes)
		{
			Node& nodeWithMesh = nodes[mesh.NodeIndex];
			if (nodeWithMesh.MeshIndex == -1) { continue; }

			std::vector<MeshPrimitive>& meshPrimitives = mesh.Primitives;
			for (MeshPrimitive& meshPrimitive : meshPrimitives)
			{

			}
		}
	}

	return true;
}

bool RenderingEngineD3D12::Render(Scene& scene)
{
	HRESULT hr;

	if (scene.state == Scene::READY) // this is to get the updated scene and render the new scene accordingly
	{
		ResetSceneForInstances(scene);
		scene.state = Scene::RUNNING;
	}

	if (scene.state == Scene::RESETTING)
	{
		WaitForPreviousFrame();
		for (int i = 0; i < kFrameBufferCount; i++)
		{
			const UINT64 value = ++m_fenceValuesCPU[i];
			m_commandQueue->Signal(m_fencesGPU[i].Get(), value);
			m_fencesGPU[i]->SetEventOnCompletion(value, m_fenceEvent);
			WaitForSingleObject(m_fenceEvent, INFINITE);
		}

		scene.state = Scene::READY;
		return true;
	}

	CHECK_FAIL(UploadSceneData(scene), "Failed to upload Scene data");

	MEASURE_START(Benchmarker::CPU_WAIT_FOR_PREVIOUS_FRAME_TIME, m_benchmarker);
	WaitForPreviousFrame();
	MEASURE_STOP(Benchmarker::CPU_WAIT_FOR_PREVIOUS_FRAME_TIME, m_benchmarker);

	static Benchmarker::GpuMetric* totalGpuFrameTimeCounter{ m_benchmarker ? totalGpuFrameTimeCounter = dynamic_cast<Benchmarker::GpuMetric*>(m_benchmarker->GeneralMetrics[Benchmarker::GPU_TOTAL_FRAME_TIME].get()) : nullptr };
	if (m_benchmarker)
	{
		void* mapped = nullptr;
		size_t timestampsSize = 2 * sizeof(UINT64) * kFrameBufferCount;
		D3D12_RANGE timestampRange{ 0, timestampsSize };
		totalGpuFrameTimeCounter->QueryResource->Map(0, &timestampRange, &mapped);

		UINT64* mappedValues = (UINT64*)mapped + m_currentBackbufferIndex * 2;
		double gpuTimeFrame = 1000.0 * (mappedValues[1] - mappedValues[0]) / (double)m_benchmarker->GpuTimestampFrequency;

		//std::cout << mappedValues[1] << " - " << mappedValues[0] << " = " << mappedValues[1] - mappedValues[0] << ", " << gpuTimeFrame << "\n";
		totalGpuFrameTimeCounter->DataPerFrame[m_benchmarker->CurrentMeasurementFrameCount] = gpuTimeFrame;

		totalGpuFrameTimeCounter->QueryResource->Unmap(0, nullptr);
	}


	hr = m_commonCommandAllocators[m_currentBackbufferIndex]->Reset();
	PROMPTFAILHR(hr, "Failed to reset COMMON command allocator");

	// Clear frame and set up RTV to be a render target --------------------------------------
	hr = m_commonCommandLists[0]->Reset(m_commonCommandAllocators[m_currentBackbufferIndex].Get(), nullptr);
	PROMPTFAILHR(hr, "Failed to reset COMMON command list A");

	if (m_benchmarker)
	{
		ComPtr<ID3D12CommandAllocator>& BenchmarkerCommandAllocator{ m_benchmarker->CommandAllocators[m_currentBackbufferIndex] };
		hr = BenchmarkerCommandAllocator->Reset();
		PROMPTFAILHR(hr, "Failed to reset BENCHMARKER command allocator");

		hr = m_benchmarker->CommandLists[0]->Reset(BenchmarkerCommandAllocator.Get(), nullptr);
		PROMPTFAILHR(hr, "Failed to reset BENCHMARKER command list 0");

		// The GPU tickers are being recorded in different command lists
		// This is because we don't have 1 single command list where all draws happen,
		// So we record the time on independent lists and order the lists to execute around the others lists accordingly
		m_benchmarker->CommandLists[0]->EndQuery(totalGpuFrameTimeCounter->QueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, m_currentBackbufferIndex * 2);

		m_benchmarker->CommandLists[0]->ResolveQueryData(
			totalGpuFrameTimeCounter->QueryHeap.Get(),
			D3D12_QUERY_TYPE_TIMESTAMP, m_currentBackbufferIndex * 2, 1,
			totalGpuFrameTimeCounter->QueryResource.Get(),
			m_currentBackbufferIndex * 2 * sizeof(UINT64));

		m_benchmarker->CommandLists[0]->Close();
	}


	CD3DX12_CPU_DESCRIPTOR_HANDLE rtvDescriptorHandle{ m_rtvDescriptorHeap->GetCPUDescriptorHandleForHeapStart(), m_currentBackbufferIndex, m_rtvDescriptorSize };
	CD3DX12_CPU_DESCRIPTOR_HANDLE dsDescriptorHandle{ m_depthStencilDescriptorHeap->GetCPUDescriptorHandleForHeapStart() };

	D3D12_RESOURCE_BARRIER barrier = CD3DX12_RESOURCE_BARRIER::Transition(
		m_renderTargets[m_currentBackbufferIndex].Get(),
		D3D12_RESOURCE_STATE_PRESENT,
		D3D12_RESOURCE_STATE_RENDER_TARGET
	);
	m_commonCommandLists[0]->ResourceBarrier(1, &barrier);

	const float clearColor[] = { 0.3f, 0.3f, 0.3f, 1.0f };
	m_commonCommandLists[0]->ClearRenderTargetView(rtvDescriptorHandle, clearColor, 0, nullptr);
	m_commonCommandLists[0]->ClearDepthStencilView(m_depthStencilDescriptorHeap->GetCPUDescriptorHandleForHeapStart(), D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

	m_commonCommandLists[0]->Close();

	// Draw the model instances -------------------------------------------------------------
	MEASURE_START(Benchmarker::CPU_WAIT_FOR_ALL_DRAWCOMMANDLISTS_RECORDING_TIME, m_benchmarker);

	std::vector<Model>& models = scene.GetModels();
	for (Model& model : models)
	{
		model.IsDrawing = true;
		SetEvent(model.DrawEvent);
	}

	// Wait for all draw threads to finish drawing
	m_drawCompleteCounter = 0;
	while (m_drawCompleteCounter < models.size())
	{
		m_drawCompleteCounter = 0;
		for (Model& model : models)
		{
			if (!model.IsDrawing) { m_drawCompleteCounter++; }
		}
	}
	MEASURE_STOP(Benchmarker::CPU_WAIT_FOR_ALL_DRAWCOMMANDLISTS_RECORDING_TIME, m_benchmarker);

	// Return RTV back to PRESENT on a new command list-----------------------------------------------------------
	hr = m_commonCommandLists[1]->Reset(m_commonCommandAllocators[m_currentBackbufferIndex].Get(), nullptr);
	PROMPTFAILHR(hr, "Failed to reset COMMON command list B");
	D3D12_RESOURCE_BARRIER barrier2 = CD3DX12_RESOURCE_BARRIER::Transition(
		m_renderTargets[m_currentBackbufferIndex].Get(),
		D3D12_RESOURCE_STATE_RENDER_TARGET,
		D3D12_RESOURCE_STATE_PRESENT
	);
	m_commonCommandLists[1]->ResourceBarrier(1, &barrier2);
	m_commonCommandLists[1]->Close();

	if (m_benchmarker)
	{
		// Reset Command List 1 here and not together with Command List 0 since you can only have 1 recording command list on the same command allocator at a given tim
		// So we have to wait for Command list 0 to finish recording and Close() it first.
		hr = m_benchmarker->CommandLists[1]->Reset(m_benchmarker->CommandAllocators[m_currentBackbufferIndex].Get(), nullptr);
		PROMPTFAILHR(hr, "Failed to reset BENCHMARKER command list 1");

		m_benchmarker->CommandLists[1]->EndQuery(totalGpuFrameTimeCounter->QueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, (m_currentBackbufferIndex * 2) + 1);

		m_benchmarker->CommandLists[1]->ResolveQueryData(
			totalGpuFrameTimeCounter->QueryHeap.Get(),
			D3D12_QUERY_TYPE_TIMESTAMP, (m_currentBackbufferIndex * 2) + 1, 1,
			totalGpuFrameTimeCounter->QueryResource.Get(),
			(1 + m_currentBackbufferIndex * 2) * sizeof(UINT64));

		m_benchmarker->CommandLists[1]->Close();
	}

	// Collect all the command lists and execute! ---------------------------------------------------------------
	m_allCommandLists.clear();
	if (m_benchmarker) { m_allCommandLists.push_back(m_benchmarker->CommandLists[0].Get()); } // Begin timestamp
	m_allCommandLists.push_back(m_commonCommandLists[0].Get()); // RENDER_TARGET -> PRESENT + Clearing the RTV and DTV
	for (Model& model : models)
	{
		m_allCommandLists.push_back(model.GetCommandList().Get());
	}
	m_allCommandLists.push_back(m_commonCommandLists[1].Get()); // PRESENT -> RENDER_TARGET
	if (m_benchmarker) { m_allCommandLists.push_back(m_benchmarker->CommandLists[1].Get()); } // Finish timestamp

	m_commandQueue->ExecuteCommandLists(m_allCommandLists.size(), m_allCommandLists.data());

	hr = m_commandQueue->Signal(m_fencesGPU[m_currentBackbufferIndex].Get(), m_fenceValuesCPU[m_currentBackbufferIndex]);
	PROMPTFAILHR(hr, "Failed to signal fence with error ");

	MEASURE_START(Benchmarker::PRESENT_TIME, m_benchmarker);
	hr = m_swapChain->Present(VSYNC, 0);
	MEASURE_STOP(Benchmarker::PRESENT_TIME, m_benchmarker);

	const std::string msg = "Failed to present backbuffer at index " + std::to_string(m_currentBackbufferIndex) + "\n";
	PROMPTFAILHR(hr, msg.c_str());


	/*if (m_benchmarker)
	{
		if (m_benchmarker->IsFirstRender)
		{
			Benchmarker::StopTime(m_benchmarker->LoadingMetricsData.LoadTimeToFirstRenderedFrame);
			m_benchmarker->IsFirstRender = false;
		}
	}*/

	return true;
}


bool RenderingEngineD3D12::DrawModelInstances(Scene& scene, Model& model)
{
	const std::string& Name = model.Name;
	ComPtr<ID3D12GraphicsCommandList> modelCommandList = model.GetCommandList();

	std::cout << "Started Model thread for: " << Name << "\n";
	std::wstring modelNameW{ Name.begin(),  Name.end() };
	std::wstring threadName{ L"Draw Thread " + modelNameW };
	SetThreadDescription(GetCurrentThread(), threadName.c_str());

	Benchmarker::GpuMetric* gpuPerModelDrawTime{};
	Benchmarker::GpuMetric* gpuPerModelPipelineStats{};
	Benchmarker::BaseMetric* drawCallsMetric{};
	if (m_benchmarker)
	{
		Benchmarker::GeneralMetricsMap& modelMetrics = m_benchmarker->PerModelMetrics[Name];
		Benchmarker::BaseMetric* gpuPerModelDrawTimeBaseMetric = modelMetrics[Benchmarker::GPU_PER_MODEL_DRAW_TIME].get();
		gpuPerModelDrawTime = dynamic_cast<Benchmarker::GpuMetric*>(gpuPerModelDrawTimeBaseMetric);

		Benchmarker::BaseMetric* gpuPerModelPipelineStatsBaseMetric = modelMetrics[Benchmarker::GPU_PER_MODEL_PIPELINE_STATS].get();
		gpuPerModelPipelineStats = dynamic_cast<Benchmarker::GpuMetric*>(gpuPerModelPipelineStatsBaseMetric);

		drawCallsMetric = m_benchmarker->GeneralMetrics[Benchmarker::GPU_NUM_DRAW_CALLS].get();
	}

	while (model.IsLoaded)
	{
		MEASURE_START_MODEL(Name, Benchmarker::CPU_PER_MODEL_WAIT_FOR_DRAWEVENT_TIME, m_benchmarker);
		WaitForSingleObject(model.DrawEvent, INFINITE);
		MEASURE_STOP_MODEL(Name, Benchmarker::CPU_PER_MODEL_WAIT_FOR_DRAWEVENT_TIME, m_benchmarker);

		ResetEvent(model.DrawEvent);
		//std::cout << Name << ": Resetting command allocator\n";
		HRESULT hr = model.GetCommandAllocator(m_currentBackbufferIndex)->Reset();
		PROMPTFAILHR(hr, "Failed to reset MODEL command allocator");

		// reset, now ready for recording
		//std::cout << Name << ": Resetting command list\n";
		hr = modelCommandList->Reset(model.GetCommandAllocator(m_currentBackbufferIndex).Get(), nullptr);
		PROMPTFAILHR(hr, "Failed to reset command LIST");

		if (m_benchmarker)
		{
			modelCommandList->EndQuery(gpuPerModelDrawTime->QueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0);
			modelCommandList->BeginQuery(gpuPerModelPipelineStats->QueryHeap.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0);
		}

		// need to get the descriptor handle so we can set it as the render target in output merger stage of pipeline
		CD3DX12_CPU_DESCRIPTOR_HANDLE rtvDescriptorHandle{ m_rtvDescriptorHeap->GetCPUDescriptorHandleForHeapStart(), m_currentBackbufferIndex, m_rtvDescriptorSize };
		CD3DX12_CPU_DESCRIPTOR_HANDLE dsDescriptorHandle{ m_depthStencilDescriptorHeap->GetCPUDescriptorHandleForHeapStart() };

		// If RTsSingleHandleToDescriptorRange (3rd arg) is TRUE, 
		// pRenderTargetDescriptors (2nd arg) points to a contiguous descriptor range (GPU offsets by descriptor size); 
		// if FALSE, it points to an array of handles (extra indirection, less efficient).
		modelCommandList->OMSetRenderTargets(1, &rtvDescriptorHandle, FALSE, &dsDescriptorHandle);
		modelCommandList->RSSetViewports(1, &m_viewport);
		modelCommandList->RSSetScissorRects(1, &m_scissorRect);
		modelCommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

		// cbuffer elements need to be 16-byte address aligned (i.e., 128 bit aligned
		Camera& camera = scene.GetCamera();
		constexpr int numLightCameraElements = 2;
		DirectX::XMFLOAT4 sceneLightDirection{ scene.LightPosition.x, scene.LightPosition.y, scene.LightPosition.z, 0.0 };
		DirectX::XMFLOAT3 cameraPos3 = camera.GetTransform().GetPosition();
		DirectX::XMFLOAT4 cameraPosition{ cameraPos3.x, cameraPos3.y, cameraPos3.z, 0.0 };
		DirectX::XMFLOAT4 lightsAndCamera[numLightCameraElements] = { sceneLightDirection, cameraPosition };

		std::vector<Mesh>& modelMeshes = model.GetMeshes();
		std::vector<Node>& modelNodes = model.GetNodesModelSpace();
		for (Mesh& mesh : modelMeshes)
		{
			Node& nodeWithMesh = modelNodes[mesh.NodeIndex];
			//std::cout << mesh.Name << "Mesh Primitives Size: " << mesh.Primitives.size() << "\n";
			for (int i = 0; i < mesh.Primitives.size(); i++)
			{
				// Graphics update
				MeshPrimitive& meshPrimitive = mesh.Primitives[i];
				modelCommandList->SetGraphicsRootSignature(meshPrimitive.RootSignature.Get());
				modelCommandList->SetPipelineState(meshPrimitive.PipelineStateObject.Get());


				for (int LOD = 0; LOD < model.NumLODs; LOD++)
				{

					if (model.GetWorldTransformsAllInstancesAtLOD(LOD).size() == 0) { continue; }

					int slot = 0;
					for (const D3D12_VERTEX_BUFFER_VIEW& vertexBufferView : meshPrimitive.LODSpecificData[LOD].VertexBufferViews)
					{
						//std::cout << "Slot: " << slot << " is at " << vertexBufferView.BufferLocation <<"\n";
						modelCommandList->IASetVertexBuffers(slot, 1, &vertexBufferView);
						slot++;
					}
					modelCommandList->IASetIndexBuffer(&meshPrimitive.LODSpecificData[LOD].IndexBufferView);

					modelCommandList->SetDescriptorHeaps(1, meshPrimitive.PrimitiveShaderVisibleDescriptorHeap.GetAddressOf());

					int rootParamIndex = 0;
					// CBVs
					D3D12_GPU_DESCRIPTOR_HANDLE descriptorHandle = meshPrimitive.PrimitiveShaderVisibleDescriptorHeap->GetGPUDescriptorHandleForHeapStart();
					modelCommandList->SetGraphicsRootDescriptorTable(rootParamIndex, descriptorHandle);
					rootParamIndex++;

					// SRVs for WorldTransformAllInstances at a given LOD
					descriptorHandle.ptr += m_descriptorHandleIncrementSizeCBVSRVUAV * (3 + LOD); // since there are 3 CBVs and LOD number of SRVs before
					modelCommandList->SetGraphicsRootDescriptorTable(rootParamIndex, descriptorHandle);
					rootParamIndex++;

					descriptorHandle.ptr += m_descriptorHandleIncrementSizeCBVSRVUAV * (model.NumLODs - LOD - 1); // get to the texture area
					// SRVs for Textures
					if (meshPrimitive.Textures.size() > 0)
					{
						descriptorHandle.ptr += m_descriptorHandleIncrementSizeCBVSRVUAV;
						modelCommandList->SetGraphicsRootDescriptorTable(rootParamIndex, descriptorHandle);
						rootParamIndex++;
					}

					// Root Constants
					modelCommandList->SetGraphicsRoot32BitConstants(rootParamIndex, numLightCameraElements * 4, &lightsAndCamera, 0);
					rootParamIndex++;

					modelCommandList->DrawIndexedInstanced(
						meshPrimitive.LODSpecificData[LOD].NumIndices,
						model.GetWorldTransformsAllInstancesAtLOD(LOD).size(),
						0, 0, 0);

					if (m_benchmarker)
					{
						drawCallsMetric->DataPerFrame[m_benchmarker->CurrentMeasurementFrameCount]++;
					}
				}
			}
		}

		if (m_benchmarker)
		{
			//std::cout << Name << ": Stop GPU queries\n";
			modelCommandList->EndQuery(gpuPerModelDrawTime->QueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 1);
			modelCommandList->EndQuery(gpuPerModelPipelineStats->QueryHeap.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0);

			// Read the gpu per model draw time ----------------------------------------------------------------------------
			/*D3D12_RESOURCE_BARRIER queryBarrier = CD3DX12_RESOURCE_BARRIER::Transition(
				gpuPerModelDrawTime->QueryResource.Get(),
				D3D12_RESOURCE_STATE_COMMON,
				D3D12_RESOURCE_STATE_COPY_DEST
			);
			modelCommandList->ResourceBarrier(1, &queryBarrier);*/

			modelCommandList->ResolveQueryData(
				gpuPerModelDrawTime->QueryHeap.Get(),
				D3D12_QUERY_TYPE_TIMESTAMP, 0, 2,
				gpuPerModelDrawTime->QueryResource.Get(),
				0);

			void* mapped = nullptr;
			D3D12_RANGE timestampRange{ 0,2 * sizeof(UINT64) }; // 2 since start and stop values
			gpuPerModelDrawTime->QueryResource->Map(0, &timestampRange, &mapped);

			UINT64* mappedValues = (UINT64*)mapped;
			double gpuTimeFrame = 1000.0 * (mappedValues[1] - mappedValues[0]) / (double)m_benchmarker->GpuTimestampFrequency;
			gpuPerModelDrawTime->DataPerFrame[m_benchmarker->CurrentMeasurementFrameCount] = gpuTimeFrame;

			// Read the gpu per model pipeline stats ----------------------------------------------------------------------------
			D3D12_RESOURCE_BARRIER queryBarrierPipelineStats = CD3DX12_RESOURCE_BARRIER::Transition(
				gpuPerModelPipelineStats->QueryResource.Get(),
				D3D12_RESOURCE_STATE_COMMON,
				D3D12_RESOURCE_STATE_COPY_DEST
			);
			modelCommandList->ResourceBarrier(1, &queryBarrierPipelineStats);

			modelCommandList->ResolveQueryData(
				gpuPerModelPipelineStats->QueryHeap.Get(),
				D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0, 1,
				gpuPerModelPipelineStats->QueryResource.Get(),
				0);

			void* mappedPipelineStats = nullptr;
			D3D12_RANGE pipelineStatsRange{ 0, sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS) };
			gpuPerModelPipelineStats->QueryResource->Map(0, &pipelineStatsRange, &mappedPipelineStats);
			D3D12_QUERY_DATA_PIPELINE_STATISTICS* statValues = (D3D12_QUERY_DATA_PIPELINE_STATISTICS*)mappedPipelineStats;

			Benchmarker::GeneralMetricsMap& modelMetrics = m_benchmarker->PerModelMetrics[Name];
			int currentFrame = m_benchmarker->CurrentMeasurementFrameCount;
			modelMetrics[Benchmarker::GPU_PER_MODEL_IA_PRIMITIVES]->DataPerFrame[currentFrame] = statValues->IAPrimitives;
			modelMetrics[Benchmarker::GPU_PER_MODEL_IA_VERTICES]->DataPerFrame[currentFrame] = statValues->IAVertices;
			modelMetrics[Benchmarker::GPU_PER_MODEL_VS_INVOCATIONS]->DataPerFrame[currentFrame] = statValues->VSInvocations;
			modelMetrics[Benchmarker::GPU_PER_MODEL_CINVOCATIONS]->DataPerFrame[currentFrame] = statValues->CInvocations;
			modelMetrics[Benchmarker::GPU_PER_MODEL_CPRIMITIVES]->DataPerFrame[currentFrame] = statValues->CPrimitives;
			modelMetrics[Benchmarker::GPU_PER_MODEL_PS_INVOCATIONS]->DataPerFrame[currentFrame] = statValues->PSInvocations;
		}

		hr = modelCommandList->Close();
		model.IsDrawing = false;
	}

	std::cout << "Exiting Draw Thread for " << Name << "\n";
	return true;
}

bool RenderingEngineD3D12::CreatePipelineStatsQueryHeapAndResource(Benchmarker::GpuMetric& gpuMetric)
{
	D3D12_QUERY_HEAP_DESC pipelineStatsQueryHeapDesc{};
	pipelineStatsQueryHeapDesc.Type = D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS;
	pipelineStatsQueryHeapDesc.Count = 1;
	HRESULT hr = m_device->CreateQueryHeap(&pipelineStatsQueryHeapDesc, IID_PPV_ARGS(gpuMetric.QueryHeap.GetAddressOf()));
	PROMPTFAILHR(hr, "Failed to create pipeline stats query heap. ");

	D3D12_HEAP_PROPERTIES pipelineStatsDataResourceHeapProperties{ D3D12_HEAP_TYPE_READBACK };
	D3D12_RESOURCE_DESC pipelineStatsDataResourceDesc{};
	pipelineStatsDataResourceDesc.Alignment = 0;
	pipelineStatsDataResourceDesc.DepthOrArraySize = 1;
	pipelineStatsDataResourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
	pipelineStatsDataResourceDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
	pipelineStatsDataResourceDesc.Format = DXGI_FORMAT_UNKNOWN;
	pipelineStatsDataResourceDesc.Height = 1;
	pipelineStatsDataResourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
	pipelineStatsDataResourceDesc.MipLevels = 1;
	pipelineStatsDataResourceDesc.SampleDesc = { 1, 0 };
	pipelineStatsDataResourceDesc.Width = sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS);
	m_device->CreateCommittedResource(
		&pipelineStatsDataResourceHeapProperties,
		D3D12_HEAP_FLAG_NONE,
		&pipelineStatsDataResourceDesc,
		D3D12_RESOURCE_STATE_COMMON,
		nullptr,
		IID_PPV_ARGS(gpuMetric.QueryResource.GetAddressOf())
	);
}

bool RenderingEngineD3D12::CreateTimestampQueryHeapAndResource(Benchmarker::GpuMetric& gpuMetric, int numElements)
{
	D3D12_QUERY_HEAP_DESC gpuMetricTimestampQueryHeapDesc{};
	gpuMetricTimestampQueryHeapDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
	gpuMetricTimestampQueryHeapDesc.Count = numElements;
	HRESULT hr = m_device->CreateQueryHeap(&gpuMetricTimestampQueryHeapDesc, IID_PPV_ARGS(gpuMetric.QueryHeap.GetAddressOf()));
	PROMPTFAILHR(hr, "Failed to create timestamp query heap. ");

	D3D12_HEAP_PROPERTIES gpuMetricDataResourceHeapProperties{ D3D12_HEAP_TYPE_READBACK };
	D3D12_RESOURCE_DESC gpuMetricDataResourceDesc{};
	gpuMetricDataResourceDesc.Alignment = 0;
	gpuMetricDataResourceDesc.DepthOrArraySize = 1;
	gpuMetricDataResourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
	gpuMetricDataResourceDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
	gpuMetricDataResourceDesc.Format = DXGI_FORMAT_UNKNOWN;
	gpuMetricDataResourceDesc.Height = 1;
	gpuMetricDataResourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
	gpuMetricDataResourceDesc.MipLevels = 1;
	gpuMetricDataResourceDesc.SampleDesc = { 1, 0 };
	gpuMetricDataResourceDesc.Width = numElements * sizeof(UINT64);
	m_device->CreateCommittedResource(
		&gpuMetricDataResourceHeapProperties,
		D3D12_HEAP_FLAG_NONE,
		&gpuMetricDataResourceDesc,
		D3D12_RESOURCE_STATE_COMMON,
		nullptr,
		IID_PPV_ARGS(gpuMetric.QueryResource.GetAddressOf())
	);
}

bool RenderingEngineD3D12::CreateTextureResource(Texture& texture)
{
	// For UMA or NUMA, Textures should be on the DEFAULT heap (and not UPLOAD/GPU_UPLOAD) if frequently read
	// because the movement from UPLOAD->DEFAULT swizzles the texture, which improves caching

	D3D12_RESOURCE_DESC textureDefaultResourceDesc{};
	textureDefaultResourceDesc.Alignment = 0;
	textureDefaultResourceDesc.DepthOrArraySize = 1;
	textureDefaultResourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
	textureDefaultResourceDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
	textureDefaultResourceDesc.Format = texture.Format;
	textureDefaultResourceDesc.Height = texture.Height;
	textureDefaultResourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
	textureDefaultResourceDesc.MipLevels = 1;
	textureDefaultResourceDesc.SampleDesc = { 1,0 };
	textureDefaultResourceDesc.Width = texture.Width;

	D3D12_HEAP_PROPERTIES textureDefaultHeapProperties{ D3D12_HEAP_TYPE_GPU_UPLOAD };
	HRESULT hr = m_device->CreateCommittedResource(
		&textureDefaultHeapProperties,
		D3D12_HEAP_FLAG_NONE,
		&textureDefaultResourceDesc,
		D3D12_RESOURCE_STATE_COMMON,
		nullptr,
		IID_PPV_ARGS(texture.GPUResource.GetAddressOf()));

	PROMPTFAILHR(hr, "Failed to create committed resource for texture " + std::to_string(texture.Type) + " default heap");

	return true;
}

bool RenderingEngineD3D12::CreateBufferResource(ComPtr<ID3D12Resource>& bufferResource, size_t bufferSize)
{

	if (bufferSize == 0)
	{
		std::cerr << "Cannot create buffer resource of size 0\n";
		return false;
	}

	// For UMA, buffers can be on the UPLOAD heap and get comparable GPU-side access times/performance as DEFAULT
	// with the advantage being one less required copy
	// This is not true for Textures due to the swizzled nature of textures in a DEFAULT heap.

	D3D12_RESOURCE_DESC bufferResourceDesc{};
	bufferResourceDesc.Alignment = 0;
	bufferResourceDesc.DepthOrArraySize = 1;
	bufferResourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
	bufferResourceDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
	bufferResourceDesc.Format = DXGI_FORMAT_UNKNOWN;
	bufferResourceDesc.Height = 1;
	bufferResourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
	bufferResourceDesc.MipLevels = 1;
	bufferResourceDesc.SampleDesc = { 1,0 };
	bufferResourceDesc.Width = bufferSize;

	//std::cout << "Buffer resource size: " << bufferSizeBytes << "\n";

	//D3D12_HEAP_PROPERTIES bufferHeapProperties{ D3D12_HEAP_TYPE_GPU_UPLOAD };
	CD3DX12_HEAP_PROPERTIES bufferHeapProperties(D3D12_HEAP_TYPE_UPLOAD);
	HRESULT hr = m_device->CreateCommittedResource(
		&bufferHeapProperties,
		D3D12_HEAP_FLAG_NONE,
		&bufferResourceDesc,
		D3D12_RESOURCE_STATE_COMMON,
		nullptr,
		IID_PPV_ARGS(bufferResource.GetAddressOf()));

	//std::cout << "Buffer resource when creating: " << bufferResource << "\n";
	PROMPTFAILHR(hr, "Failed to create buffer resource");

	return true;
}

// Assumes n*256-byte aligned rows in a texture
bool RenderingEngineD3D12::UploadTexture(Texture& texture, bool useWriteToSubResource)
{
	HRESULT hr;

	if (texture.GPUResource == nullptr)
	{
		std::cout << "Cannot upload texture, gpu resource does not exist!";
		return false;
	}

	if (useWriteToSubResource)
	{
		//D3D12_BOX texBox = { 0, 0, 0, texture->Width, texture->Height, 1 };
		hr = texture.GPUResource->WriteToSubresource(0, &texture.TexBox, texture.PixelData, texture.Width * texture.NumChannels, 1);

		PROMPTFAILHR(hr, "Failed to write texture " + std::to_string(texture.Type) + " to subresource, ");
	}
	else
	{
		PROMPTFAILHR(0, "Upload heap to default heap approach not set up for uploading textures");
	}

	return true;
}



bool RenderingEngineD3D12::Shutdown(Scene& scene)
{
	HRESULT hr;

	WaitForPreviousFrame();

	for (int i = 0; i < kFrameBufferCount; i++)
	{
		const UINT64 value = ++m_fenceValuesCPU[i];
		m_commandQueue->Signal(m_fencesGPU[i].Get(), value);
		m_fencesGPU[i]->SetEventOnCompletion(value, m_fenceEvent);
		WaitForSingleObject(m_fenceEvent, INFINITE);
	}

	// close the fence event
	CloseHandle(m_fenceEvent);
	m_fenceEvent = nullptr;

	std::vector<Model>& models = scene.GetModels();
	models.clear();

	for (std::thread& modelThread : m_threads)
	{
		modelThread.join();
	}

	BOOL isFullscreen = FALSE;

	if (m_swapChain)
	{
		hr = m_swapChain->GetFullscreenState(&isFullscreen, nullptr);

		if (SUCCEEDED(hr) && isFullscreen)
		{
			m_swapChain->SetFullscreenState(FALSE, nullptr);
		}
	}

	return true;
}
