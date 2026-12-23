// AS primitive order and local UVs; shared by RT any-hit and ray-query candidates.
struct CoverageTriangle {vec4 uv01,uv2Alpha;ivec4 textureInfo;};
layout(binding=IRIS_COVERAGE_BINDING_BASE,std430) readonly buffer CoverageInstances {uint coverageOffsets[];};
layout(binding=IRIS_COVERAGE_BINDING_BASE+1,std430) readonly buffer CoverageTriangles {CoverageTriangle coverageTriangles[];};
layout(binding=IRIS_COVERAGE_BINDING_BASE+2,std430) readonly buffer CoverageAlpha {float coverageAlpha[];};
float coverageTexel(ivec3 info,ivec2 xy){
    xy=(xy%info.yz+info.yz)%info.yz;return coverageAlpha[info.x+xy.y*info.y+xy.x];
}
bool covered(uint instance,uint primitive,vec2 bary,bool front){
    CoverageTriangle t=coverageTriangles[coverageOffsets[instance]+primitive];
    if(!front && t.textureInfo.w==0)return false;
    float alpha=t.uv2Alpha.z;
    if(t.textureInfo.x>=0){
        vec2 uv=t.uv01.xy*(1-bary.x-bary.y)+t.uv01.zw*bary.x+t.uv2Alpha.xy*bary.y;
        vec2 p=fract(uv)*vec2(t.textureInfo.yz)-.5;ivec2 xy=ivec2(floor(p));vec2 f=fract(p);
        alpha*=mix(mix(coverageTexel(t.textureInfo.xyz,xy),coverageTexel(t.textureInfo.xyz,xy+ivec2(1,0)),f.x),
                   mix(coverageTexel(t.textureInfo.xyz,xy+ivec2(0,1)),coverageTexel(t.textureInfo.xyz,xy+ivec2(1,1)),f.x),f.y);
    }
    return alpha>=t.uv2Alpha.w;
}
