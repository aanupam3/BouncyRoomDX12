#include "Macros.h"
#include "Model.h"
#include <fstream>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "d3dx12.h"

#include <filesystem>
#include <variant>

Model::Model(std::string modelDirectoryPath, std::string name, int numLODs, int numInstances)
	: ModelDirectoryPath(modelDirectoryPath), Name(name), NumLODs(numLODs), NumInstances(numInstances)
{
	std::cout << "Creating model: " << Name << "\n";

	if (!GenerateLODData(NumLODs))
	{
		std::cout << "Failed to generate LOD meshes!\n";
		return;
	};

	m_worldTransformsAllInstancesPerLOD.resize(NumLODs);
	m_worldTransformsAllInstancesResourcePerLOD.resize(NumLODs);
	m_modelLODData.clear();
	m_modelLODData.resize(NumLODs);
	for (int LOD = 0; LOD < NumLODs; LOD++)
	{

		//ALIGN_256(model.NumInstances * MATRIX4X4_NUMELEMENTS * sizeof(float))
		m_worldTransformsAllInstancesPerLOD[LOD].reserve(NumInstances);

		ModelLODSpecificData& lodData = m_modelLODData[LOD];

		std::string modelLODSceneRootName = ModelDirectoryPath + "scene" + m_lodAffixTerm + std::to_string(LOD);

		// scene_LOD_{N}.gltf
		lodData.GLTFPath = modelLODSceneRootName + ".gltf";
		lodData.BinPath = modelLODSceneRootName + ".bin";

		// Extract data from GLTF
		std::ifstream glTFFile{ lodData.GLTFPath };
		if (!glTFFile.is_open())
		{
			std::cout << "Could not find .gltf at path: " + lodData.GLTFPath << "\n";
			return;
		}

		nlohmann::json parsedglTF{ nlohmann::json::parse(glTFFile) };
		lodData.ModelJson = parsedglTF.get<ModelGLTF::ModelJson>();
		std::ifstream binFile{ lodData.BinPath, std::ios::binary };
		if (!binFile.is_open())
		{
			std::cout << "Did not find binary at " << lodData.BinPath << "!\n";
			return;
		}

		const UINT binFileSize = lodData.ModelJson.buffers[0].byteLength;
		lodData.BinData.resize(binFileSize);

		binFile.seekg(0, std::ios::beg);
		binFile.read((char*)lodData.BinData.data(), binFileSize);
	}

	SetMeshes();
	SetNodes();

	// Used to trigger draws
	DrawEvent = CreateEventA(nullptr, TRUE, FALSE, Name.c_str());
	IsLoaded = true;
}

Model::~Model()
{
	IsLoaded = false;

	for (Mesh& mesh : m_meshes)
	{
		for (MeshPrimitive& meshPrimitive : mesh.Primitives)
		{
			for (int textureIndex = 0; textureIndex < meshPrimitive.Textures.size(); textureIndex++)
			{
				Texture& texture = meshPrimitive.Textures.at(textureIndex);

				stbi_image_free(texture.PixelData);
				texture.PixelData = nullptr;
			}
			meshPrimitive.Textures.clear();

			for (int LOD = 0; LOD < NumLODs; LOD++)
			{
				meshPrimitive.LODSpecificData[LOD].VertexBufferViews.clear();
			}
		}
	}

	m_meshes.clear();
	m_nodesModelSpace.clear();
	m_modelLODData.clear();

	m_commandList->Close();

	CloseHandle(DrawEvent);
	DrawEvent = nullptr;
}


// Right now we just copy the original gltfs and bins and rename them to have a suffix _LOD_{N}, where N is the LOD number
// Later this is where we will implement the Garland-Heckbert Decimation via Pair Contraction algorithm
// 


// Load each mesh primitive's vertex and indices data into separate buffers
// Use the LOG algorithm to manipulate/decimate those
// Write them back into the same locations as the original binary (turn remaining values to -inf)
// Update the glTF counts for each attribute and index per mesh primitive
bool Model::GenerateLODData(int numLODs)
{
	std::string modelBaseSceneBinPath = ModelDirectoryPath + "scene.bin";
	std::string modelBaseSceneGLTFPath = ModelDirectoryPath + "scene.gltf";

	// =========================================================================================
	// Check if LOD bin/gltf files already exist
	bool lodFilesExist = true;
	for (int LOD = 0; LOD < NumLODs; LOD++)
	{
		std::string modelLODSceneRootPath = ModelDirectoryPath + "scene" + m_lodAffixTerm + std::to_string(LOD);

		if (std::filesystem::exists(modelLODSceneRootPath + ".gltf"))
		{
			std::cout << "LOD " << LOD << " file exists for model, skipping generation\n";
		}
		else
		{
			// if even one level is not there, we will regenerate all
			lodFilesExist = false;
			break;
		}
	}

	if (lodFilesExist) { return true; }

	// Load up the bin and GLTF-----------------------------------------------------------------
	std::ifstream glTFFile{ modelBaseSceneGLTFPath };
	if (!glTFFile.is_open())
	{
		std::cout << "Could not find .gltf at path: " + modelBaseSceneGLTFPath << "\n";
		return false;
	}

	nlohmann::json parsedglTF{ nlohmann::json::parse(glTFFile) };
	ModelGLTF::ModelJson baseModelJson = parsedglTF.get<ModelGLTF::ModelJson>();
	std::ifstream binFile{ modelBaseSceneBinPath, std::ios::binary };
	if (!binFile.is_open())
	{
		std::cout << "Did not find binary at " << modelBaseSceneBinPath << "!\n";
		return false;
	}

	const UINT binFileSize = baseModelJson.buffers[0].byteLength;
	std::vector<byte> baseModelBinData{};
	baseModelBinData.resize(binFileSize);

	binFile.seekg(0, std::ios::beg);
	binFile.read((char*)baseModelBinData.data(), binFileSize);

	// ======================================================================================================================
	// Create copies of the bin and glTF for each LOD. 
	// These will be later modified to contain new data: vertex/index data in the bin, and updated counts in the glTF
	m_modelLODData.resize(numLODs);
	for (int LOD = 0; LOD < NumLODs; LOD++)
	{
		std::string modelLODSceneRootName = ModelDirectoryPath + "scene" + m_lodAffixTerm + std::to_string(LOD);

		// scene_LOD_{N}.gltf
		m_modelLODData[LOD].GLTFPath = modelLODSceneRootName + ".gltf";
		std::filesystem::copy_file(modelBaseSceneGLTFPath, m_modelLODData[LOD].GLTFPath, std::filesystem::copy_options::overwrite_existing);
		std::cout << Name << ": Created " << m_modelLODData[LOD].GLTFPath << "\n";

		// scene_LOD_{N}.bin
		m_modelLODData[LOD].BinPath = modelLODSceneRootName + ".bin";
		std::filesystem::copy_file(modelBaseSceneBinPath, m_modelLODData[LOD].BinPath, std::filesystem::copy_options::overwrite_existing);
		std::cout << Name << ": Created " << m_modelLODData[LOD].BinPath << "\n";


		// Load up the data for each LOD ---------------------------------------------------
		std::ifstream lodGLTFFile{ m_modelLODData[LOD].GLTFPath };
		if (!lodGLTFFile.is_open())
		{
			std::cout << "Could not find .gltf at path: " + m_modelLODData[LOD].GLTFPath << "\n";
			return false;
		}

		nlohmann::json lodParsedglTF{ nlohmann::json::parse(lodGLTFFile) };
		m_modelLODData[LOD].ModelJson = lodParsedglTF.get<ModelGLTF::ModelJson>();

		std::ifstream lodBinFile{ m_modelLODData[LOD].BinPath, std::ios::binary };
		if (!lodBinFile.is_open())
		{
			std::cout << "Did not find binary at " << m_modelLODData[LOD].BinPath << "!\n";
			return false;
		}
		const UINT lodBinFileSize = m_modelLODData[LOD].ModelJson.buffers[0].byteLength;
		m_modelLODData[LOD].BinData.resize(lodBinFileSize);
		std::vector<byte>& lodModelBinValues = m_modelLODData[LOD].BinData;

		lodBinFile.seekg(0, std::ios::beg);
		lodBinFile.read((char*)lodModelBinValues.data(), lodBinFileSize);
	}

	// ======================================================================================================================
	// Goal now is to create LOD mesh primitives for each OG mesh primitive and write them to a new binary and gltf for each LOD level
	std::cout << "----------------- " << Name << " -------------------------\n";
	for (ModelGLTF::Mesh glTFMesh : baseModelJson.meshes)
	{
		std::cout << glTFMesh.name << "\n";
		for (ModelGLTF::MeshPrimitive glTFMeshPrimitive : glTFMesh.primitives)
		{
			nlohmann::json attributes = glTFMeshPrimitive.attributes;

			std::unordered_map <std::string, LODRelevantBuffer> lodDataMap;
			lodDataMap.reserve(attributes.size());

			// -------------------------------------------------------------------------------------------------------------
			// Get the vertex data for each attribute and store them as separate arrays for easy manipulation by the LOD mesh generator
			for (auto& [attributeName, accessorIndex] : attributes.items())
			{
				LODRelevantBuffer vertexAttributeData{};

				ModelGLTF::Accessor attributeAccessor = baseModelJson.accessors[accessorIndex.get<int>()];
				ModelGLTF::BufferView attributeBufferViewInfo = baseModelJson.bufferViews[attributeAccessor.bufferView];

				UINT attributeLocation = static_cast<UINT>(attributeAccessor.byteOffset + attributeBufferViewInfo.byteOffset);
				UINT attributeAllVerticesSize = static_cast<UINT>(attributeAccessor.count * attributeBufferViewInfo.byteStride);
				UINT attributePerVertexSize = static_cast<UINT>(attributeBufferViewInfo.byteStride); // size of each vertex buffer attribute

				std::string& attributeType = baseModelJson.accessors[accessorIndex.get<int>()].type;
				if (attributeType == "VEC4") {
					std::vector<DirectX::XMFLOAT4> attributeData(attributeAccessor.count);
					memcpy(attributeData.data(), &baseModelBinData[attributeLocation], attributeAllVerticesSize);
					vertexAttributeData = { attributeType, attributeData };
				}
				else if (attributeType == "VEC3") {
					std::vector<DirectX::XMFLOAT3> attributeData(attributeAccessor.count);
					memcpy(attributeData.data(), &baseModelBinData[attributeLocation], attributeAllVerticesSize);
					vertexAttributeData = { attributeType, attributeData };
				}
				else if (attributeType == "VEC2") {
					std::vector<DirectX::XMFLOAT2> attributeData(attributeAccessor.count);
					memcpy(attributeData.data(), &baseModelBinData[attributeLocation], attributeAllVerticesSize);
					vertexAttributeData = { attributeType, attributeData };
				}
				else if (attributeType == "SCALAR") {
					std::vector<float> attributeData(attributeAccessor.count);
					memcpy(attributeData.data(), &baseModelBinData[attributeLocation], attributeAllVerticesSize);
					vertexAttributeData = { attributeType, attributeData };
				}

				lodDataMap.emplace(attributeName, vertexAttributeData);
			}

			// -------------------------------------------------------------------------------------------------------------
			// Collect index data for this mesh primitive into its own buffer for easy manipulation
			// Note that the index buffer view in a gltf file are not the unique indices, it is a list of consecutive indices that make up triangles (for mode ==4)
			// e.g., 0, 1, 2, 0, 1, 3, 2, 3, 4 where the triangles are deduced as (0,1,2), (0,1,3), (2,3,4) by the pipeline automatically
			LODRelevantBuffer indicesAttributeData{};

			ModelGLTF::Accessor indicesAccessor = baseModelJson.accessors[glTFMeshPrimitive.indices];
			ModelGLTF::BufferView indicesBufferView = baseModelJson.bufferViews[indicesAccessor.bufferView];

			int byteStride{};
			switch (indicesAccessor.componentType)
			{
			case ModelGLTF::ComponentType::UInt:
			case ModelGLTF::ComponentType::Float:
				byteStride = 4;
				break;

			case ModelGLTF::ComponentType::Short:
			case ModelGLTF::ComponentType::UShort:
				byteStride = 2;
				break;

			case ModelGLTF::ComponentType::Byte:
			case ModelGLTF::ComponentType::UByte:
				byteStride = 1;
				break;
			}
			// if the data in the bin is already int then number of elements for an int array should be the same, if not then we need to accomodate
			std::vector<int> indices(indicesAccessor.count * (sizeof(int) / byteStride));
			memcpy(indices.data(), &baseModelBinData[indicesAccessor.byteOffset + indicesBufferView.byteOffset], indicesAccessor.count * sizeof(int));
			indicesAttributeData = { "SCALAR", indices };

			lodDataMap.emplace("INDICES", indicesAttributeData);

			// ======================================================================================================================
			// Generate new vertex and index values
			// Make a map of a map: [LOD, [Attribute, AttributeData]] where attribute refers to both the vertex attributes as well as index buffer
			std::unordered_map <int, std::unordered_map <std::string, LODRelevantBuffer>> decimatedLODDataMapPerLOD{};
			decimatedLODDataMapPerLOD.reserve(NumLODs);
			for (int LOD = 0; LOD < NumLODs; LOD++)
			{
				decimatedLODDataMapPerLOD.emplace(LOD, lodDataMap);
				DecimateMesh(decimatedLODDataMapPerLOD[LOD], LOD);
			}

			// =============================================================================================================================
			// For each LOD, copy the decimated maps into the LOD scene_LOD_{N}.bin files with the new vertex/index values, and update the accessor/bufferView counts in the glTF
			// Note that we are not moving any elements around in the binary, everything beyond the updated values will become inf and ignored by the renderer
			for (auto& [LOD, lodDataMap] : decimatedLODDataMapPerLOD)
			{
				ModelGLTF::ModelJson& lodModelJson = m_modelLODData[LOD].ModelJson;

				std::fstream lodBinFile{ m_modelLODData[LOD].BinPath, std::ios::in | std::ios::out | std::ios::binary };
				if (!lodBinFile.is_open())
				{
					std::cout << "Did not find binary at " << m_modelLODData[LOD].BinPath << "!\n";
					return false;
				}

				std::ifstream lodGLTFFile{ m_modelLODData[LOD].GLTFPath };
				if (!lodGLTFFile.is_open())
				{
					std::cout << "Could not find .gltf at path: " + m_modelLODData[LOD].GLTFPath << "\n";
					return false;
				}
				std::cout << "Parsing: " << m_modelLODData[LOD].GLTFPath << "\n";
				nlohmann::json lodGlTFJson{ nlohmann::json::parse(lodGLTFFile) };
				//lodGLTFFile >> lodGlTFJson;

				// Vertex Attributes
				for (auto& [attributeName, accessorIndexJson] : attributes.items())
				{
					LODRelevantBuffer& vertexAttributeData{ lodDataMap[attributeName] };

					int accessorIndex = accessorIndexJson.get<int>();
					ModelGLTF::Accessor attributeAccessor = lodModelJson.accessors[accessorIndex];
					ModelGLTF::BufferView attributeBufferViewInfo = lodModelJson.bufferViews[attributeAccessor.bufferView];

					UINT attributeLocation = static_cast<UINT>(attributeAccessor.byteOffset + attributeBufferViewInfo.byteOffset);
					UINT attributeAllVerticesSize = static_cast<UINT>(attributeAccessor.count * attributeBufferViewInfo.byteStride);
					UINT attributePerVertexSize = static_cast<UINT>(attributeBufferViewInfo.byteStride); // size of each vertex buffer attribute

					// Overwrite the values in the lod bin files with the newly calculated buffers
					std::string& attributeType = lodModelJson.accessors[accessorIndex].type;
					if (attributeType == "VEC4") {
						std::vector<DirectX::XMFLOAT4>& attributeData = std::get<std::vector<DirectX::XMFLOAT4>>(lodDataMap[attributeName].Data);
						lodBinFile.seekg(attributeLocation, std::ios::beg);
						lodBinFile.write((char*)attributeData.data(), attributeAllVerticesSize);
					}
					else if (attributeType == "VEC3") {
						std::vector<DirectX::XMFLOAT3>& attributeData = std::get<std::vector<DirectX::XMFLOAT3>>(lodDataMap[attributeName].Data);
						lodBinFile.seekg(attributeLocation, std::ios::beg);
						lodBinFile.write((char*)attributeData.data(), attributeAllVerticesSize);
					}
					else if (attributeType == "VEC2") {
						std::vector<DirectX::XMFLOAT2>& attributeData = std::get<std::vector<DirectX::XMFLOAT2>>(lodDataMap[attributeName].Data);
						lodBinFile.seekg(attributeLocation, std::ios::beg);
						lodBinFile.write((char*)attributeData.data(), attributeAllVerticesSize);
					}
					else if (attributeType == "SCALAR") {
						std::vector<float>& attributeData = std::get<std::vector<float>>(lodDataMap[attributeName].Data);
						lodBinFile.seekg(attributeLocation, std::ios::beg);
						lodBinFile.write((char*)attributeData.data(), attributeAllVerticesSize);
					}

					lodGlTFJson["accessors"][accessorIndex]["count"] = lodDataMap[attributeName].ValidValuesCount;
					std::cout << "Accessor: " << accessorIndex << " count " << lodGlTFJson["accessors"][accessorIndex]["count"] << "\n";
				}

				// Overwrite the Index Buffer data in the lod bin and gltf
				std::vector<int> indicesData = std::get<std::vector<int>>(lodDataMap["INDICES"].Data); //(indicesAccessor.count * (sizeof(int) / byteStride));
				lodBinFile.seekg(static_cast<UINT>(indicesAccessor.byteOffset + indicesBufferView.byteOffset), std::ios::beg);
				lodBinFile.write((char*)indicesData.data(), indicesAccessor.count * sizeof(int));
				lodGlTFJson["accessors"][glTFMeshPrimitive.indices]["count"] = lodDataMap["INDICES"].ValidValuesCount;
				std::cout << "Accessor: " << glTFMeshPrimitive.indices << " count " << lodGlTFJson["accessors"][glTFMeshPrimitive.indices]["count"] << "\n";
				lodGLTFFile.close(); // safer to close first since the pointer has reached somewhere in the middle/end

				std::ofstream outputFile{ m_modelLODData[LOD].GLTFPath, std::ios::trunc };
				if (outputFile.is_open())
				{
					std::cout << "Copying to GLTF file\n";
					outputFile << lodGlTFJson.dump(2);
				}
			}
		}
	}
	return true;
}

// Reduce the number of vertices/triangles using the source values, turning the removed ones into inf
void Model::DecimateMesh(std::unordered_map<std::string, LODRelevantBuffer>& lodDataMap, int lod)
{
	std::cout << "Decimating for LOD: " << lod << "\n";

	LODRelevantBuffer& positionBufferContainer = lodDataMap["POSITION"];
	std::vector<DirectX::XMFLOAT3>& positionBufferData = std::get <std::vector<DirectX::XMFLOAT3>>(positionBufferContainer.Data);
	UINT newValidVertexCount = positionBufferData.size() / (1 + lod);
	UINT totalVertexCount = positionBufferData.size();

	for (auto& [name, attributeLodDataContainer] : lodDataMap)
	{
		if (name == "INDICES")
		{
			std::vector<int>& indicesData = std::get< std::vector<int>>(attributeLodDataContainer.Data);
			std::vector<int> newIndicesData{};
			newIndicesData.resize(indicesData.size());

			int j = 0;
			// We need to move in sets of 3 (1 triangle at a time) and remove the entire triangle if even one of its vertices is decimated
			for (int i = 0; i < indicesData.size() - 3; i += 3)
			{
				if (indicesData[i] >= newValidVertexCount
					|| indicesData[i + 1] >= newValidVertexCount
					|| indicesData[i + 2] >= newValidVertexCount)
				{
					continue;
				}

				memcpy(newIndicesData.data() + j, indicesData.data() + i, 3 * sizeof(int));
				j += 3;
			}

			if (j < indicesData.size())
			{
				// set the remaining to inf
				memset(newIndicesData.data() + j, INFINITE, (indicesData.size() - j) * sizeof(int));
			}
			memcpy(indicesData.data(), newIndicesData.data(), indicesData.size() * sizeof(int)); // overwrite the original
			attributeLodDataContainer.ValidValuesCount = j;
			continue;
		}

		// For testing purposes, we're keeping the original data upto a reduced vertex count, and setting the rest to INFINITE
		std::string& attributeType = attributeLodDataContainer.Type;
		if (attributeType == "VEC4") {
			std::vector<DirectX::XMFLOAT4>& attributeData = std::get<std::vector<DirectX::XMFLOAT4>>(lodDataMap[name].Data);
			memset(attributeData.data() + newValidVertexCount, INFINITE, (totalVertexCount - newValidVertexCount) * sizeof(DirectX::XMFLOAT4));
		}
		else if (attributeType == "VEC3") {
			std::vector<DirectX::XMFLOAT3>& attributeData = std::get<std::vector<DirectX::XMFLOAT3>>(lodDataMap[name].Data);
			memset(attributeData.data() + newValidVertexCount, INFINITE, (totalVertexCount - newValidVertexCount) * sizeof(DirectX::XMFLOAT3));
		}
		else if (attributeType == "VEC2") {
			std::vector<DirectX::XMFLOAT2>& attributeData = std::get<std::vector<DirectX::XMFLOAT2>>(lodDataMap[name].Data);
			memset(attributeData.data() + newValidVertexCount, INFINITE, (totalVertexCount - newValidVertexCount) * sizeof(DirectX::XMFLOAT2));
		}
		else if (attributeType == "SCALAR") {
			std::vector<float>& attributeData = std::get<std::vector<float>>(lodDataMap[name].Data);
			memset(attributeData.data() + newValidVertexCount, INFINITE, (totalVertexCount - newValidVertexCount) * sizeof(float));
		}
		attributeLodDataContainer.ValidValuesCount = newValidVertexCount;
	}
}

bool Model::CreateCommandAllocators(ComPtr<ID3D12Device>& device, const int numFrameBuffers)
{
	HRESULT hr;
	m_commandAllocators.resize(numFrameBuffers);
	// Need as many as frame buffer count since we can't reset while one is executing, and there will be
	// multiple executing simultaneously as we attempt to fill the backbuffers while the front is scanning out
	for (int i = 0; i < numFrameBuffers; i++)
	{
		hr = device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
			IID_PPV_ARGS(m_commandAllocators[i].GetAddressOf()));

		PROMPTFAILHR(hr, "Failed to Create Command Allocator at index " + std::to_string(i));

		m_commandAllocators[i]->Reset();
	}

	return true;
}

bool Model::CreateCommandLists(ComPtr<ID3D12Device>& device)
{
	HRESULT hr;

	hr = device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_commandAllocators[0].Get(), NULL, IID_PPV_ARGS(m_commandList.GetAddressOf()));

	PROMPTFAILHR(hr, "Failed to create command list");

	m_commandList->Close();

	return true;
}

void Model::SetMeshVertexBufferViews(int meshIndex)
{
	Mesh& mesh = m_meshes[meshIndex];

	for (UINT primitiveIndex = 0; primitiveIndex < mesh.Primitives.size(); primitiveIndex++)
	{
		MeshPrimitive& meshPrimitive = mesh.Primitives[primitiveIndex];

		// Attributes will also stay the same across LODs, so we can just use the first LOD 
		nlohmann::json attributes = m_modelLODData[0].ModelJson.meshes[meshIndex].primitives[primitiveIndex].attributes;
		UINT numAttributes = static_cast<UINT>(attributes.size());

		// attributeName is the key, accessorIndex is the value
		int attributeIndex = 0;
		meshPrimitive.AttributeNames.resize(numAttributes);

		for (auto& [attributeName, accessorIndex] : attributes.items())
		{
			for (int LOD = 0; LOD < meshPrimitive.LODSpecificData.size(); LOD++)
			{
				// Accessors, bufferviews, and binaries will be different for each LOD, so we must use the actual LOD info
				const ModelGLTF::ModelJson& modelJsonLOD = m_modelLODData[LOD].ModelJson;

				ModelGLTF::Accessor attributeAccessor = modelJsonLOD.accessors[accessorIndex.get<int>()];
				ModelGLTF::BufferView attributeBufferViewInfo = modelJsonLOD.bufferViews[attributeAccessor.bufferView];

				std::vector<D3D12_VERTEX_BUFFER_VIEW>& meshPrimitiveVBVs = meshPrimitive.LODSpecificData[LOD].VertexBufferViews;
				D3D12_VERTEX_BUFFER_VIEW vertexBufferView{};
				vertexBufferView.BufferLocation = m_modelLODData[LOD].BinResource->GetGPUVirtualAddress() + attributeAccessor.byteOffset + attributeBufferViewInfo.byteOffset;
				vertexBufferView.SizeInBytes = attributeAccessor.count * attributeBufferViewInfo.byteStride;
				vertexBufferView.StrideInBytes = attributeBufferViewInfo.byteStride; // size of each vertex buffer position attribute
				meshPrimitiveVBVs.push_back(vertexBufferView);
			}

			/*std::cout << "MeshIndex " << meshIndex << ", BufferView " << attributeName << ":\n"
			<< "Offset: " << vertexBufferView.BufferLocation << "\n"
			<< "Size: " << vertexBufferView.SizeInBytes << "\n"
			<< "Stride: " << vertexBufferView.StrideInBytes << "\n";*/

			meshPrimitive.AttributeNames[attributeIndex] = attributeName;
			UINT semanticIndex = 0;

			// Dont want the semantic name to be TEXCOORD_1 like in the glTF file, so we re-assign it explicitly here
			if (attributeName.find("TEXCOORD") != std::string::npos)
			{
				meshPrimitive.AttributeNames[attributeIndex] = "TEXCOORD";
				semanticIndex = std::stoi(attributeName.substr(9));
			}

			D3D12_INPUT_ELEMENT_DESC inputLayoutElement{};
			inputLayoutElement.AlignedByteOffset = 0;
			inputLayoutElement.InputSlot = attributeIndex;
			inputLayoutElement.InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
			inputLayoutElement.SemanticName = meshPrimitive.AttributeNames[attributeIndex].c_str();
			inputLayoutElement.SemanticIndex = semanticIndex;
			/*std::cout << "Attribute semantic name: " << meshPrimitive->AttributeNames[attributeIndex]
				<< ", semantic index: " << semanticIndex << "\n";*/

				// Accessor names/types will be the same across all LODs, so just use the first LOD
			const std::string& attributeType = m_modelLODData[0].ModelJson.accessors[accessorIndex.get<int>()].type;
			if (attributeType == "VEC4") { inputLayoutElement.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; }
			else if (attributeType == "VEC3") { inputLayoutElement.Format = DXGI_FORMAT_R32G32B32_FLOAT; }
			else if (attributeType == "VEC2") { inputLayoutElement.Format = DXGI_FORMAT_R32G32_FLOAT; }
			else if (attributeType == "SCALAR") { inputLayoutElement.Format = DXGI_FORMAT_R32_FLOAT; }

			meshPrimitive.InputLayoutList.push_back(inputLayoutElement);

			attributeIndex++;
		}
		meshPrimitive.InputLayout.NumElements = numAttributes;
		meshPrimitive.InputLayout.pInputElementDescs = meshPrimitive.InputLayoutList.data();
	}
}

void Model::SetMeshIndexBufferView(int meshIndex)
{
	Mesh& mesh = m_meshes[meshIndex];

	for (int i = 0; i < mesh.Primitives.size(); i++)
	{
		MeshPrimitive& meshPrimitive = mesh.Primitives[i];

		for (int LOD = 0; LOD < meshPrimitive.LODSpecificData.size(); LOD++)
		{
			const ModelGLTF::ModelJson& modelJsonLOD = m_modelLODData[LOD].ModelJson;

			ModelGLTF::Accessor accessor = modelJsonLOD.accessors[modelJsonLOD.meshes[meshIndex].primitives[i].indices];
			ModelGLTF::BufferView bufferView = modelJsonLOD.bufferViews[accessor.bufferView];

			int byteStride{};
			switch (accessor.componentType)
			{
			case ModelGLTF::ComponentType::UInt:
			case ModelGLTF::ComponentType::Float:
				byteStride = 4;
				break;

			case ModelGLTF::ComponentType::Short:
			case ModelGLTF::ComponentType::UShort:
				byteStride = 2;
				break;

			case ModelGLTF::ComponentType::Byte:
			case ModelGLTF::ComponentType::UByte:
				byteStride = 1;
				break;
			}

			D3D12_INDEX_BUFFER_VIEW& meshPrimitiveIndexBufferView = meshPrimitive.LODSpecificData[LOD].IndexBufferView;
			meshPrimitiveIndexBufferView.BufferLocation = m_modelLODData[LOD].BinResource->GetGPUVirtualAddress() + accessor.byteOffset + bufferView.byteOffset;
			meshPrimitiveIndexBufferView.SizeInBytes = accessor.count * byteStride;
			meshPrimitiveIndexBufferView.Format = DXGI_FORMAT_R32_UINT;

			meshPrimitive.LODSpecificData[LOD].NumIndices = accessor.count;
		}
	}
}



bool Model::CreateRootSignature(MeshPrimitive& meshPrimitive, ComPtr<ID3D12Device>& device)
{
	std::vector<D3D12_ROOT_PARAMETER> rootParams{};

	// Layout ------------------------
	// Descriptor Table 1:
	//	Descriptor at b0: VPMatrix (CBV)
	//	Descriptor at b1: MeshPrimitiveModelSpaceTransformBuffer(CBV)
	//  Descriptor at b2: MeshPrimitiveColorFactors(CBV)
	// Descriptor Table 2:
	//	t0: WorldRootTransformBufferAllInstances(SRV) at LOD 0
	//  t1: WorldRootTransformBufferAllInstances(SRV) at LOD 1
	//  ...
	//  tN: WorldRootTransformBufferAllInstances(SRV) at LOD N
	// Descriptor Table 3: 
	//	tN+1: Texture 1 (SRV)
	//	tN+2: Texture 2 (SRV)
	//  ...
	// Descriptor Table 4:
	//	b3: Light Direction (Constants)
	rootParams.reserve(4); // 3 tables + 1 lightDirectionAndCameraPosition constant

	// ------------- Table 1: CBVs -----------------------------------------------
	// First table contains both CBVs
	D3D12_ROOT_DESCRIPTOR_TABLE rootCBVsDescTable{};

	D3D12_DESCRIPTOR_RANGE rootVPMatrixBufferDescRange{};
	rootVPMatrixBufferDescRange.BaseShaderRegister = 0; //b0
	rootVPMatrixBufferDescRange.NumDescriptors = 1;
	rootVPMatrixBufferDescRange.OffsetInDescriptorsFromTableStart = 0;
	rootVPMatrixBufferDescRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_CBV;

	D3D12_DESCRIPTOR_RANGE rootMeshPrimitiveModelSpaceTransformDescRange{};
	rootMeshPrimitiveModelSpaceTransformDescRange.BaseShaderRegister = 1; //b1
	rootMeshPrimitiveModelSpaceTransformDescRange.NumDescriptors = 1;
	rootMeshPrimitiveModelSpaceTransformDescRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
	rootMeshPrimitiveModelSpaceTransformDescRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_CBV;

	D3D12_DESCRIPTOR_RANGE rootMeshPrimitiveColorFactorsDescRange{};
	rootMeshPrimitiveColorFactorsDescRange.BaseShaderRegister = 2; //b2
	rootMeshPrimitiveColorFactorsDescRange.NumDescriptors = 1;
	rootMeshPrimitiveColorFactorsDescRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
	rootMeshPrimitiveColorFactorsDescRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_CBV;

	constexpr UINT numCBVDescriptorRanges = 3;
	rootCBVsDescTable.NumDescriptorRanges = numCBVDescriptorRanges;
	std::array<D3D12_DESCRIPTOR_RANGE, numCBVDescriptorRanges> cbvDescriptorRanges{ rootVPMatrixBufferDescRange, rootMeshPrimitiveModelSpaceTransformDescRange, rootMeshPrimitiveColorFactorsDescRange };
	rootCBVsDescTable.pDescriptorRanges = cbvDescriptorRanges.data();

	D3D12_ROOT_PARAMETER rootParamCBVs{};
	rootParamCBVs.DescriptorTable = rootCBVsDescTable;
	rootParamCBVs.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParamCBVs.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	rootParams.emplace_back(rootParamCBVs);

	// ------------- Table 2: WorldRootTransformBufferAllInstances SRV for 1 LOD (since we draw instances per LOD, not all together) -----------------------------------
	D3D12_DESCRIPTOR_RANGE allInstancesSRVDescRange{};
	allInstancesSRVDescRange.BaseShaderRegister = 0; //t0
	allInstancesSRVDescRange.NumDescriptors = 1;
	allInstancesSRVDescRange.OffsetInDescriptorsFromTableStart = 0;
	allInstancesSRVDescRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;

	D3D12_ROOT_DESCRIPTOR_TABLE rootAllInstancesSRVTable{};
	rootAllInstancesSRVTable.NumDescriptorRanges = 1;
	rootAllInstancesSRVTable.pDescriptorRanges = &allInstancesSRVDescRange;

	D3D12_ROOT_PARAMETER rootParamAllInstancesSRV{};
	rootParamAllInstancesSRV.DescriptorTable = rootAllInstancesSRVTable;
	rootParamAllInstancesSRV.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParamAllInstancesSRV.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	rootParams.emplace_back(rootParamAllInstancesSRV);

	// ------------- Table 3: Textures SRV -----------------------------------------------------------

	std::vector<Texture>& meshTextures = meshPrimitive.Textures;
	UINT numTextures = static_cast<UINT>(meshTextures.size());
	std::vector<D3D12_DESCRIPTOR_RANGE> rootTextSrvDescriptorRanges{ numTextures };
	if (numTextures > 0)
	{
		for (int i = 0; i < numTextures; i++)
		{
			Texture& meshTexture = meshTextures[i];

			switch (meshTexture.Type)
			{
			case NORMAL:
				rootTextSrvDescriptorRanges[i].BaseShaderRegister = 1; //t1
				break;
			case OCCLUSION:
				rootTextSrvDescriptorRanges[i].BaseShaderRegister = 2;
				break;
			case EMISSIVE:
				rootTextSrvDescriptorRanges[i].BaseShaderRegister = 3;
				break;
			case METALLIC_ROUGHNESS:
				rootTextSrvDescriptorRanges[i].BaseShaderRegister = 4;
				break;
			case PBR_BASE:
				rootTextSrvDescriptorRanges[i].BaseShaderRegister = 5;
				break;
			default:
				rootTextSrvDescriptorRanges[i].BaseShaderRegister = 1;
			}

			rootTextSrvDescriptorRanges[i].NumDescriptors = 1;
			rootTextSrvDescriptorRanges[i].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
			rootTextSrvDescriptorRanges[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
		}

		D3D12_ROOT_DESCRIPTOR_TABLE rootTexSrvDescriptorTable{};
		rootTexSrvDescriptorTable.NumDescriptorRanges = numTextures;
		rootTexSrvDescriptorTable.pDescriptorRanges = rootTextSrvDescriptorRanges.data();

		D3D12_ROOT_PARAMETER rootParamTextures{};
		rootParamTextures.DescriptorTable = rootTexSrvDescriptorTable;
		rootParamTextures.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
		rootParamTextures.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

		rootParams.emplace_back(rootParamTextures);
	}


	// ---------------- Constants -----------------------------

	D3D12_ROOT_CONSTANTS rootConstantsLightAndCamera{};
	rootConstantsLightAndCamera.Num32BitValues = 8;
	rootConstantsLightAndCamera.ShaderRegister = 3; //b3
	rootConstantsLightAndCamera.RegisterSpace = 0;

	D3D12_ROOT_PARAMETER rootParamLightAndCamera{};
	rootParamLightAndCamera.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
	rootParamLightAndCamera.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
	rootParamLightAndCamera.Constants = rootConstantsLightAndCamera;

	rootParams.emplace_back(rootParamLightAndCamera);


	// ------------------ Static sampler --------------------------
	D3D12_STATIC_SAMPLER_DESC textureSampler{}; // needs to be accessible rootSignatureDesc so has to be in the same scope as it

	//D3D12_DESCRIPTOR_RANGE rootTextSamplerDescriptorRange{};
	//rootTextSamplerDescriptorRange.BaseShaderRegister = 0; //t0
	//rootTextSamplerDescriptorRange.NumDescriptors = 1;
	//rootTextSamplerDescriptorRange.OffsetInDescriptorsFromTableStart = 0;
	//rootTextSamplerDescriptorRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;

	//D3D12_ROOT_DESCRIPTOR_TABLE rootSamplerDescriptorTable{};
	//rootSamplerDescriptorTable.NumDescriptorRanges = 1;
	//rootSamplerDescriptorTable.pDescriptorRanges = &rootTextSrvDescriptorRange;

	/*rootParams[2].DescriptorTable = rootSamplerDescriptorTable;
	rootParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;*/

	// ----------------- root signature definition ------------------------------------------
	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
	rootSignatureDesc.NumParameters = rootParams.size();
	rootSignatureDesc.pParameters = rootParams.data();

	if (meshPrimitive.Textures.size() > 0)
	{
		textureSampler.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
		textureSampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		textureSampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		textureSampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		textureSampler.ShaderRegister = 0; //s0
		textureSampler.RegisterSpace = 0;
		rootSignatureDesc.NumStaticSamplers = 1;
		rootSignatureDesc.pStaticSamplers = &textureSampler;
	}

	ComPtr<ID3DBlob> signature{};
	ComPtr<ID3DBlob> errorBlob{};

	HRESULT hr = D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, signature.GetAddressOf(), errorBlob.GetAddressOf());
	if (FAILED(hr) && errorBlob)
	{
		std::cout << static_cast<const char*>(errorBlob->GetBufferPointer()) << "\n";
	}
	PROMPTFAILHR(hr, "Failed to assign root signature blob! ");
	hr = device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(meshPrimitive.RootSignature.GetAddressOf()));
	PROMPTFAILHR(hr, "Failed to create root signature! ");

	return true;
}

bool Model::CreatePipelineStateObject(MeshPrimitive& meshPrimitive, ComPtr<ID3D12RootSignature> rootSignature, ComPtr<ID3D12Device>& device)
{
	HRESULT hr;
	D3D12_GRAPHICS_PIPELINE_STATE_DESC graphicsPipelineStateDesc{};
	graphicsPipelineStateDesc.InputLayout = meshPrimitive.InputLayout;
	graphicsPipelineStateDesc.pRootSignature = rootSignature.Get();
	graphicsPipelineStateDesc.VS = { meshPrimitive.Shaders[0].BinData.data(), meshPrimitive.Shaders[0].BinSize };
	graphicsPipelineStateDesc.PS = { meshPrimitive.Shaders[1].BinData.data(), meshPrimitive.Shaders[1].BinSize };
	graphicsPipelineStateDesc.NumRenderTargets = 1;
	graphicsPipelineStateDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
	graphicsPipelineStateDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	graphicsPipelineStateDesc.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
	graphicsPipelineStateDesc.RasterizerState = CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);

	D3D12_DEPTH_STENCIL_DESC dsDesc{};
	dsDesc.DepthEnable = TRUE;
	dsDesc.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
	dsDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
	dsDesc.StencilEnable = FALSE;
	dsDesc.StencilReadMask = D3D12_DEFAULT_STENCIL_READ_MASK;
	dsDesc.StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;
	const D3D12_DEPTH_STENCILOP_DESC defaultStencilOp =
	{ D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS };
	dsDesc.FrontFace = defaultStencilOp;
	dsDesc.BackFace = defaultStencilOp;

	graphicsPipelineStateDesc.DepthStencilState = dsDesc;
	graphicsPipelineStateDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
	graphicsPipelineStateDesc.SampleMask = 0xffffff; // point sampling
	graphicsPipelineStateDesc.SampleDesc = { 1, 0 };

	graphicsPipelineStateDesc.pRootSignature = meshPrimitive.RootSignature.Get();
	hr = device->CreateGraphicsPipelineState(&graphicsPipelineStateDesc, IID_PPV_ARGS(meshPrimitive.PipelineStateObject.GetAddressOf()));
	PROMPTFAILHR(device->GetDeviceRemovedReason(), "Failed to create graphics pipeline state object. ");

	return true;
}

void Model::SetMeshes()
{
	if (m_modelLODData.size() == 0)
	{
		std::cerr << "No model LOD meshes found when trying to set textures and colors!\n";
		return;
	}


	// Mesh metadata should be the same across all model LODs and their glTFs 
	// its just the same mesh, just with modified vertices/indices in the binary it references
	// So we can just pick the first one and use that
	ModelGLTF::ModelJson& modelJson = m_modelLODData[0].ModelJson;

	int numMeshes = modelJson.meshes.size();
	m_meshes.resize(numMeshes);
	for (UINT meshIndex = 0; meshIndex < numMeshes; meshIndex++)
	{
		Mesh& mesh = m_meshes[meshIndex];
		mesh.Name = modelJson.meshes[meshIndex].name;

		UINT numMeshPrimitives = modelJson.meshes[meshIndex].primitives.size();
		mesh.Primitives.resize(numMeshPrimitives);

		SetMeshTexturesAndColors(meshIndex, mesh);
		SetMeshShaders(mesh);
	}
}

void Model::SetNodes()
{
	if (m_modelLODData.size() == 0)
	{
		std::cerr << "No model LOD meshes found when trying to set textures and colors!\n";
		return;
	}

	// Node Transforms should be the same across all model LODs and their glTFs, so just pick one
	ModelGLTF::ModelJson& modelJson = m_modelLODData[0].ModelJson;

	UINT numNodes = static_cast<UINT>(modelJson.nodes.size());
	m_nodesModelSpace.clear();
	m_nodesModelSpace.resize(numNodes);

	for (int nodeIndex = 0; nodeIndex < numNodes; nodeIndex++)
	{
		ModelGLTF::Node& nodeJson = modelJson.nodes[nodeIndex];
		Node& node = m_nodesModelSpace[nodeIndex];

		// These are in local node space
		node.NodeTransform.SetAndExtractFromTransformationMatrix(DirectX::XMMATRIX(nodeJson.matrix.data()));

		if (nodeJson.mesh != -1)
		{
			m_meshes[nodeJson.mesh].NodeIndex = nodeIndex;
			node.MeshIndex = nodeJson.mesh;
		}

		node.ChildrenNodeIndexes = nodeJson.children;
	}

	// Assign parent nodes to their children & upgrade nodes to model space from their local node space
	for (UINT nodeIndex = 0; nodeIndex < numNodes; nodeIndex++)
	{
		Node& node = m_nodesModelSpace[nodeIndex];
		for (int childNodeIndex : node.ChildrenNodeIndexes)
		{
			Node& childNode = m_nodesModelSpace[childNodeIndex];
			childNode.ParentNodeIndex = nodeIndex;

			DirectX::XMMATRIX modelSpaceMatrix =
				childNode.NodeTransform.GetTransformationMatrix() * node.NodeTransform.GetTransformationMatrix();

			childNode.NodeTransform.SetAndExtractFromTransformationMatrix(modelSpaceMatrix);
		}
	}
}

void Model::SetMeshTexturesAndColors(int meshIndex, Mesh& mesh)
{
	if (m_modelLODData.size() == 0)
	{
		std::cerr << "No model LOD meshes found when trying to set textures and colors!\n";
		return;
	}

	// Texture and Color info should be the same across all model LODs and their glTFs, so just pick one
	ModelGLTF::ModelJson& modelJson = m_modelLODData[0].ModelJson;
	for (int i = 0; i < mesh.Primitives.size(); i++)
	{
		MeshPrimitive& meshPrimitive = mesh.Primitives[i];

		meshPrimitive.LODSpecificData.resize(m_modelLODData.size());

		int materialIndex = modelJson.meshes[meshIndex].primitives[i].material;
		ModelGLTF::Material texMaterial = modelJson.materials[materialIndex];

		// Colors
		std::vector<float>& baseColorFactor = texMaterial.pbrMetallicRoughness.baseColorFactor;
		meshPrimitive.ColorFactorsData.baseColorFactor = { baseColorFactor[0], baseColorFactor[1], baseColorFactor[2], baseColorFactor[3] };
		meshPrimitive.ColorFactorsData.metallicFactor = texMaterial.pbrMetallicRoughness.metallicFactor;
		meshPrimitive.ColorFactorsData.roughnessFactor = texMaterial.pbrMetallicRoughness.roughnessFactor;

		// Textures
		std::vector<TexIndexAndType> texIndicesAndNames{};

		int normalTexIndex = texMaterial.normalTexture.index;
		int occlusionTexIndex = texMaterial.occlusionTexture.index;
		int emissiveTexIndex = texMaterial.emissiveTexture.index;
		int metallicRoughnessTexIndex = texMaterial.pbrMetallicRoughness.metallicRoughnessTexture.index;
		int pbrBaseColorTexIndex = texMaterial.pbrMetallicRoughness.baseColorTexture.index;

		if (normalTexIndex >= 0) { texIndicesAndNames.push_back({ normalTexIndex, NORMAL }); }
		if (occlusionTexIndex >= 0) { texIndicesAndNames.push_back({ occlusionTexIndex, OCCLUSION }); }
		if (emissiveTexIndex >= 0) { texIndicesAndNames.push_back({ emissiveTexIndex, EMISSIVE }); }
		if (metallicRoughnessTexIndex >= 0) { texIndicesAndNames.push_back({ metallicRoughnessTexIndex, METALLIC_ROUGHNESS }); }
		if (pbrBaseColorTexIndex >= 0) { texIndicesAndNames.push_back({ pbrBaseColorTexIndex, PBR_BASE }); }

		for (TexIndexAndType& texIndexAndName : texIndicesAndNames)
		{
			ModelGLTF::Texture texMetaData = modelJson.textures[texIndexAndName.Index];

			int imgIndex = texMetaData.source;
			ModelGLTF::Image texImage = modelJson.images[imgIndex];

			std::string texPath = ModelDirectoryPath + texImage.uri;
			//std::cout << "\nTexture image path: " << texPath;

			Texture texture{};
			int tempWidth{};
			int tempHeight{};
			int tempNumChannels{};

			texture.PixelData = stbi_load(texPath.c_str(), &tempWidth, &tempHeight, &tempNumChannels, 4);
			texture.Width = static_cast<UINT>(tempWidth);
			texture.Height = static_cast<UINT>(tempHeight);
			texture.NumChannels = 4;
			texture.TexSizeBytes = texture.Width * texture.Height * texture.NumChannels;
			texture.TexBox = { 0, 0, 0, texture.Width, texture.Height, 1 };
			texture.Path = texPath;
			texture.Type = texIndexAndName.TextureType;

			//std::cout << "\nTexture dimensions: (" << texture->Width << "," << texture->Height << "), numChannels:" << texture->NumChannels << "\n";
			meshPrimitive.Textures.push_back(texture);
		}
	}
}

void Model::SetMeshShaders(Mesh& mesh)
{
	std::string shaderBinPath = "./shaderBin/";
	for (int i = 0; i < mesh.Primitives.size(); i++)
	{
		MeshPrimitive& meshPrimitive = mesh.Primitives[i];
		meshPrimitive.Shaders.clear();
		meshPrimitive.Shaders.reserve(2);

		// TODO: Make generic for any type of shader
		Shader vertexShader{};
		vertexShader.BinPath = shaderBinPath + mesh.Name + "_VertexShader.cso";
		//std::cout << "\nVertex Shader path: " << vertexShader.BinPath << "\n";
		vertexShader.Type = ShaderType::VERTEX;
		Utils::LoadBinaryData(vertexShader.BinPath, vertexShader.BinData, vertexShader.BinSize);
		meshPrimitive.Shaders.push_back(vertexShader);

		Shader pixelShader{};
		pixelShader.BinPath = shaderBinPath + mesh.Name + "_PixelShader.cso";
		//std::cout << "\Pixel Shader path: " << pixelShader.BinPath << "\n";
		pixelShader.Type = ShaderType::PIXEL;
		Utils::LoadBinaryData(pixelShader.BinPath, pixelShader.BinData, pixelShader.BinSize);
		meshPrimitive.Shaders.push_back(pixelShader);
	}
}



// Test if mappings are correct
/*for (auto& [attributeName, attributeBinData] : attributeDataMap)
{
	std::cout << "................... " << attributeName << " .................\n";

	if (attributeBinData.Type == "VEC4")
	{
		std::vector<DirectX::XMFLOAT4>& data = std::get<std::vector<DirectX::XMFLOAT4>>(attributeBinData.Data);
		for (int i = 0; i < data.size(); i++)
		{
			std::cout << "(" << data[i].x << ", " << data[i].y << ", " << data[i].z << ", " << data[i].w << ")\n";
		}
	}
	else if (attributeBinData.Type == "VEC3")
	{
		std::vector<DirectX::XMFLOAT3>& data = std::get<std::vector<DirectX::XMFLOAT3>>(attributeBinData.Data);
		for (int i = 0; i < data.size(); i++)
		{
			std::cout << "(" << data[i].x << ", " << data[i].y << ", " << data[i].z << ")\n";
		}
	}
	else if (attributeBinData.Type == "VEC2")
	{
		std::vector<DirectX::XMFLOAT2>& data = std::get<std::vector<DirectX::XMFLOAT2>>(attributeBinData.Data);
		for (int i = 0; i < data.size(); i++)
		{
			std::cout << "(" << data[i].x << ", " << data[i].y << ")\n";
		}
	}
	else if (attributeBinData.Type == "SCALAR")
	{
		std::vector<float>& data = std::get<std::vector<float>>(attributeBinData.Data);
		for (int i = 0; i < data.size(); i++)
		{
			std::cout << data[i] << "\n";
		}
	}

	// for (auto& [attributeName, attributeBinData] : lodDataMap)
	//{
	//	if (attributeName == "INDICES")
	//	{
	//		//std::cout << "................... " << attributeName << " .................\n";
	//		std::cout << "Byte stride: " << byteStride << "\n";
	//		std::vector<int>& data = std::get<std::vector<int>>(attributeBinData.Data);
	//		std::cout << "Data count: " << data.size() << "\n";
	//		for (int i = 0; i < data.size(); i++)
	//		{
	//			std::cout << "[" << i << ": " << data[i] << "], ";
	//		}
	//	}
	//}
	//std::cout << "\n";
}*/