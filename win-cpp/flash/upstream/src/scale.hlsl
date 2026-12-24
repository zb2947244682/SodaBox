Texture2D<float4> desktop : register(t0);
SamplerState linearSampler : register(s0);
struct Output {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
};
Output vertex(uint id : SV_VertexID) {
    Output v;
    v.uv = float2((id << 1) & 2, id & 2);
    v.position = float4(v.uv.x * 2 - 1, 1 - v.uv.y * 2, 0, 1);
    return v;
}
float4 scale(Output v) : SV_TARGET {
    return float4(desktop.Sample(linearSampler, v.uv).rgb, 1);
}
