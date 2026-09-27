#pragma once
#include "Macros.h"
#include "ModelGLTF.h"
#include "Transform.h"
#include <array>
#include <nlohmann/json.hpp>
#include <variant>
#include <wrl.h>

typedef unsigned char byte;
using Microsoft::WRL::ComPtr;

enum TexType
{
	NORMAL,
	OCCLUSION,
	EMISSIVE,
	METALLIC_ROUGHNESS,
	PBR_BASE
};

struct TexIndexAndType
{
	int Index{};
	TexType TextureType{};
};

struct Texture
{
	UINT TexDataOffset{};
	UINT TexSizeBytes{};
	TexType Type;
	UINT Width{};
	UINT Height{};
	UINT NumChannels{};
	DXGI_FORMAT Format{ DXGI_FORMAT_R8G8B8A8_UNORM };
	std::string Path{};
	D3D12_BOX TexBox{};

	byte* PixelData{};
	ComPtr<ID3D12Resource> GPUResource{};
};

enum ShaderType
{
	VERTEX = 0,
	PIXEL
};

struct Shader
{
	ShaderType Type{};
	std::string BinPath{};
	std::vector<byte> BinData{};
	size_t BinSize{ 0 };
};

struct ColorFactors
{
	DirectX::XMFLOAT4 baseColorFactor{ 1, 1, 1, 1 };
	float metallicFactor{};
	float roughnessFactor{};
};

struct MeshPrimitiveLODSpecificData
{
	std::vector<D3D12_VERTEX_BUFFER_VIEW> VertexBufferViews{};
	D3D12_INDEX_BUFFER_VIEW IndexBufferView{};
	UINT NumIndices{};
};

struct MeshPrimitive
{
	std::vector<std::string> AttributeNames{};
	std::vector<MeshPrimitiveLODSpecificData> LODSpecificData{};
	std::vector<Shader> Shaders{};

	std::vector<Texture> Textures{};
	ColorFactors ColorFactorsData{};
	ComPtr<ID3D12Resource> ColorFactorsResource{};

	ComPtr<ID3D12PipelineState> PipelineStateObject{};
	ComPtr<ID3D12RootSignature> RootSignature{};

	D3D12_INPUT_LAYOUT_DESC InputLayout{};
	std::vector<D3D12_INPUT_ELEMENT_DESC> InputLayoutList{};

	ComPtr<ID3D12DescriptorHeap> PrimitiveShaderVisibleDescriptorHeap{};
	ComPtr<ID3D12Resource> MeshPrimitiveModelSpaceTransformBufferResource{}; // matrix containing the model space transform of this mesh primitive
};

struct Node
{
	Transform NodeTransform{};
	std::vector<int> ChildrenNodeIndexes{};
	int ParentNodeIndex;
	int MeshIndex = -1;
};

struct Mesh
{
	std::string Name;
	std::vector<MeshPrimitive> Primitives;
	int NodeIndex;
};

struct ModelLODSpecificData
{
	std::string BinPath{};
	std::vector<byte> BinData{};
	ComPtr<ID3D12Resource> BinResource{};
	std::string GLTFPath{};
	ModelGLTF::ModelJson ModelJson{};
};

struct LODRelevantBuffer
{
	std::string Type{};
	std::variant<std::vector<int>, std::vector<float>, std::vector<DirectX::XMFLOAT2>, std::vector<DirectX::XMFLOAT3>, std::vector<DirectX::XMFLOAT4>> Data{};
	int ValidValuesCount{};
};


class Model
{
public:
	// Fields ------------------------------------------------------------------------------------------------------------------
	const std::string ModelDirectoryPath{};
	const std::string Name;
	const int NumLODs;
	const int NumInstances;
	HANDLE DrawEvent{};
	bool IsDrawing{};
	bool IsLoaded{};

	// Constructors/Destructors ------------------------------------------------------------------------------------------------------------------
	Model(std::string modelBasePath, std::string name = "", int numLODs = 1, int numInstances = 1);
	~Model();
	Model(const Model&) = delete;
	Model(Model&&) = default;
	Model& operator=(const Model&) = delete;
	Model& operator=(Model&&) = delete;

	// Functions
	void SetLightsAndCamera(DirectX::XMFLOAT4 lightsAndCameraConstants[]) {
		m_lightsAndCameraInfo[0] = lightsAndCameraConstants[0];
		m_lightsAndCameraInfo[1] = lightsAndCameraConstants[1];
	};

	// Creators/Setters ------------------------------------------------------------------------------------------------------------------
	//	 General
	bool CreateCommandAllocators(ComPtr<ID3D12Device>& device, const int numFrameBuffers);
	bool CreateCommandLists(ComPtr<ID3D12Device>& device);

	//	 Mesh related
	void SetMeshShaders(Mesh& mesh);
	void SetMeshTexturesAndColors(int meshIndex, Mesh& mesh);
	bool CreateRootSignature(MeshPrimitive& meshPrimitive, ComPtr<ID3D12Device>& device);
	bool CreatePipelineStateObject(MeshPrimitive& meshPrimitive, ComPtr<ID3D12RootSignature> rootSignature, ComPtr<ID3D12Device>& device);
	void SetMeshVertexBufferViews(int meshIndex);
	void SetMeshIndexBufferView(int meshIndex);

	// Getters ------------------------------------------------------------------------------------------------------------------
	const ComPtr<ID3D12CommandAllocator> GetCommandAllocator(int frameBufferIndex) { return m_commandAllocators[frameBufferIndex]; }
	const ComPtr<ID3D12GraphicsCommandList> GetCommandList() { return m_commandList; }

	std::vector<byte>& GetBinData(int LOD) { return m_modelLODData[LOD].BinData; }
	const ModelGLTF::ModelJson& GetModelJson(int LOD) const { return m_modelLODData[LOD].ModelJson; }
	ComPtr<ID3D12Resource>& GetBinResource(int LOD) { return m_modelLODData[LOD].BinResource; }
	std::vector<std::array<float, MATRIX4X4_NUMELEMENTS>>& GetWorldTransformsAllInstancesAtLOD(int LOD) { return m_worldTransformsAllInstancesPerLOD[LOD]; }
	ComPtr<ID3D12Resource>& GetWorldTransformsAllInstancesResourceAtLOD(int LOD) { return m_worldTransformsAllInstancesResourcePerLOD[LOD]; }
	std::vector<std::vector<std::array<float, MATRIX4X4_NUMELEMENTS>>>& GetWorldTransformsAllInstancesAllLODs() { return m_worldTransformsAllInstancesPerLOD; }

	std::vector<std::array<float, MATRIX4X4_NUMELEMENTS>>& GetWorldTransformsAllInstancesOverall() { return m_worldTransformsAllInstancesOverall; }

	std::vector<Mesh>& GetMeshes() { return m_meshes; }
	std::vector<Node>& GetNodesModelSpace() { return m_nodesModelSpace; }

private:
	// Fields ------------------------------------------------------------------------------------------------------------------

	// LOD (Level of Detail). Convention here: Higher LOD number = lower vertex count. 
	// So highest quality is LOD_0, then LOD_1, LOD_2, LOD_3 and so on getting progressively worse
	std::vector<ModelLODSpecificData> m_modelLODData{}; // each index corresponds to LOD level

	std::vector<DirectX::XMFLOAT4> m_lightsAndCameraInfo;

	std::vector<ComPtr<ID3D12CommandAllocator>> m_commandAllocators{};
	ComPtr<ID3D12GraphicsCommandList> m_commandList{};

	std::vector<Mesh> m_meshes{};
	std::vector<Node> m_nodesModelSpace{};

	std::vector<std::array<float, MATRIX4X4_NUMELEMENTS>> m_worldTransformsAllInstancesOverall{};
	// LOD -> Instance -> TransformBuffer
	std::vector<std::vector<std::array<float, MATRIX4X4_NUMELEMENTS>>> m_worldTransformsAllInstancesPerLOD{};
	std::vector <ComPtr<ID3D12Resource>> m_worldTransformsAllInstancesResourcePerLOD{};

	const std::string m_lodAffixTerm{ "_LOD_" };

	// Functions ------------------------------------------------------------------------------------------------------------------
	bool GenerateLODData(int numLODs);
	void SetNodes();
	void SetMeshes();

	static void DecimateMesh(std::unordered_map<std::string, LODRelevantBuffer>& lodDataMap, int lod);
};