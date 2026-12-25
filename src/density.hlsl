Texture2D<uint> histogram : register(t0);
cbuffer Tone : register(b0) {
    float2 currentCenter;
    float2 sourceCenter;
    float ratio;
    float exposure;
    float invGamma;
    float spread;
    float4 colors[8];
};
float4 screenVS(uint id : SV_VertexID) : SV_Position {
    return float4(id == 1 ? 3 : -1, id == 2 ? -3 : 1, 0, 1);
}
float count(int2 p) { return (float)histogram.Load(int3(p,0)); }
float around(int2 p, int r) {
    return count(p+int2(r,0)) + count(p-int2(r,0)) + count(p+int2(0,r)) + count(p-int2(0,r));
}
float diagonals(int2 p, int r) {
    return count(p+int2(r,r)) + count(p-int2(r,r)) + count(p+int2(-r,r)) + count(p+int2(r,-r));
}
float4 densityPS(float4 pos : SV_Position) : SV_Target {
    // During a gesture, transform the last complete texture until re-binning catches up.
    int2 p = int2(floor((pos.xy-currentCenter)*ratio + sourceCenter));
    float hits = count(p);
    float near = around(p,1) + diagonals(p,1);
    float density = 0.82*hits + 0.0225*near;
    float t = saturate(log2(1.0 + density*exposure)/7.2);
    // Keep isolated roots visible at low degree or large magnification. The
    // halo acts on the logarithmic signal, not on the original histogram.
    // Uniform per draw: dense views avoid the eight extra texture reads.
    [branch] if (spread > 0) {
        float halo = saturate(near)*0.20 + saturate(around(p,2)+diagonals(p,2))*0.055;
        t = max(t, spread*halo*sqrt(exposure));
        t = max(t, saturate(hits)*spread*0.47*sqrt(exposure));
    }
    float u = pow(saturate(t),invGamma)*7;
    int k = min(6, (int)u);
    return float4(lerp(colors[k].rgb, colors[k+1].rgb, u-k), 1);
}
