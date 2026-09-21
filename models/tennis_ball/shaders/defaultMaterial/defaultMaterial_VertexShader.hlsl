struct VS_INPUT
{
    float3 normal : NORMAL;
    float3 pos : POSITION;
    float3 tangent : TANGENT;
    float2 uv : TEXCOORD0;
    uint instanceID : SV_InstanceID;
};

struct VS_OUTPUT
{
    float4 pos : SV_POSITION;
    float3 worldPos : WORLDPOSITION;
    float3 normal : NORMAL;
    float3 tangent : TANGENT;
    float2 uv : TEXCOORD0;
};

cbuffer vpMatrixBufferContainer : register(b0)
{
    row_major float4x4 vpMatrixBuffer;
};

cbuffer MeshPrimitiveModelSpaceTransformBufferContainer : register(b1)
{
    row_major float4x4 meshPrimitiveModelSpaceTransformBuffer;
};

struct WorldRootTransformBuffersAllInstancesContainer // made a struct to accomodate row_major pattern
{
    row_major float4x4 buffer;
};

StructuredBuffer<WorldRootTransformBuffersAllInstancesContainer> worldRootTransformBuffersAllInstancesContainer : register(t0); // buffer srv


VS_OUTPUT main(VS_INPUT input)
{
    VS_OUTPUT output;
    float4x4 worldRootTransformForInstance = worldRootTransformBuffersAllInstancesContainer[input.instanceID].buffer;
    float4x4 modelToWorldMatrix = mul(meshPrimitiveModelSpaceTransformBuffer, worldRootTransformForInstance);
    float4x4 wvp = mul(modelToWorldMatrix, vpMatrixBuffer);
    
    float4 worldPos = mul(float4(input.pos, 1.0f), modelToWorldMatrix);
    output.pos = mul(worldPos, vpMatrixBuffer);
    output.uv = input.uv;
    output.normal = normalize(mul(input.normal, (float3x3) modelToWorldMatrix));
    output.tangent = input.tangent;
    output.worldPos = worldPos.xyz;
    return output;
    
    //VS_OUTPUT output;
   
    //output.pos = float4(input.pos, 1.0f);
    //output.uv = input.uv;
    //output.normal = input.normal;
    //output.tangent = input.tangent;
    //output.worldPos = input.pos;
    //return output;
}