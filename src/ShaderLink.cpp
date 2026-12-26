#include "ShaderLink.h"
#include "MaterialSources.h"
#ifdef GW2VR_MATERIAL_PROGRAMS
#include "MaterialPrograms.h"
#endif
#include <d3d11.h>
#include <d3d11shader.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <future>
#include <thread>
#include <unordered_set>
#include <cstring>
#include <vector>

namespace vr {
namespace {
using Microsoft::WRL::ComPtr;

bool fail(std::string* reason, const char* text) {
    if (reason) *reason = text;
    return false;
}

struct Field {
    std::string semantic, type;
    UINT slot;
    BYTE mask;

    bool operator==(const Field& other) const {
        return semantic == other.semantic && type == other.type && slot == other.slot && mask == other.mask;
    }
};
struct Layout {
    std::vector<Field> fields;
    UINT position = ~0u;
};

bool reflect(const void* bytes, std::size_t size, D3D11_SHADER_VERSION_TYPE stage,
             ComPtr<ID3D11ShaderReflection>& result, D3D11_SHADER_DESC& desc) {
    if (!bytes || size < 32 || std::memcmp(bytes, "DXBC", 4) ||
        FAILED(D3DReflect(bytes, size, IID_PPV_ARGS(&result))) || !result ||
        FAILED(result->GetDesc(&desc)) || D3D11_SHVER_GET_TYPE(desc.Version) != UINT(stage)) return false;
    const auto major = D3D11_SHVER_GET_MAJOR(desc.Version);
    const auto minor = D3D11_SHVER_GET_MINOR(desc.Version);
    return (major == 5 && minor == 0) || (major == 4 && minor <= 1 &&
           (stage == D3D11_SHVER_VERTEX_SHADER || stage == D3D11_SHVER_PIXEL_SHADER));
}

// Emit only fixed HLSL tokens. Never interpolate arbitrary strings from DXBC.
const char* interpolant(const char* semantic) {
    constexpr const char* names[] = {"TEXCOORD", "COLOR", "NORMAL", "TANGENT", "BINORMAL",
                                    "POSITION", "BLENDINDICES", "BLENDWEIGHT"};
    for (const auto name : names)
        if (_stricmp(semantic, name) == 0) return name;
    return nullptr;
}

bool layout(ID3D11ShaderReflection* shader, UINT count, bool input, Layout& result, std::string* reason) {
    std::array<BYTE, D3D11_VS_OUTPUT_REGISTER_COUNT> used{};
    if (!count || count > 4 * used.size()) return fail(reason, "Unsupported parameter count");
    for (UINT i = 0; i < count; ++i) {
        D3D11_SIGNATURE_PARAMETER_DESC p{};
        const auto hr = input ? shader->GetInputParameterDesc(i, &p) : shader->GetOutputParameterDesc(i, &p);
        if (FAILED(hr) || !p.SemanticName || p.Stream || p.MinPrecision != D3D_MIN_PRECISION_DEFAULT ||
            p.Register >= used.size() || !p.Mask || p.Mask > 15 || (used[p.Register] & p.Mask))
            return fail(reason, "Invalid, overlapping or unsupported register");
        used[p.Register] |= p.Mask;

        std::string semantic;
        if (p.SystemValueType == D3D_NAME_POSITION) {
            if (result.position != ~0u || _stricmp(p.SemanticName, "SV_Position") ||
                p.SemanticIndex || p.ComponentType != D3D_REGISTER_COMPONENT_FLOAT32 ||
                p.Mask != 15 || (p.ReadWriteMask & 15) != (input ? 15 : 0))
                return fail(reason, "Expected one fully used float4 SV_Position");
            result.position = p.Register;
            semantic = "SV_Position";
        } else {
            const auto name = interpolant(p.SemanticName);
            if (p.SystemValueType != D3D_NAME_UNDEFINED || !name || p.SemanticIndex >= 32)
                return fail(reason, "Unsupported interpolant or additional system value");
            semantic = name + std::to_string(p.SemanticIndex);
        }
        for (const auto& field : result.fields)
            if (field.semantic == semantic) return fail(reason, "Duplicate semantic");

        unsigned mask = p.Mask;
        while (!(mask & 1)) mask >>= 1;
        if (mask & (mask + 1)) return fail(reason, "Noncontiguous component mask");
        const char* type = p.ComponentType == D3D_REGISTER_COMPONENT_FLOAT32 ? "float" :
                           p.ComponentType == D3D_REGISTER_COMPONENT_SINT32 ? "int" :
                           p.ComponentType == D3D_REGISTER_COMPONENT_UINT32 ? "uint" : nullptr;
        if (!type) return fail(reason, "Unsupported component type");
        const unsigned width = mask == 15 ? 4 : mask == 7 ? 3 : mask == 3 ? 2 : 1;
        result.fields.push_back({semantic, type + std::to_string(width), p.Register, p.Mask});
    }
    return result.position != ~0u || fail(reason, "Missing SV_Position");
}

bool vertexLayout(const void* vs, std::size_t size, Layout& result, std::string* reason) {
    ComPtr<ID3D11ShaderReflection> shader;
    D3D11_SHADER_DESC d{};
    if (!reflect(vs, size, D3D11_SHVER_VERTEX_SHADER, shader, d))
        return fail(reason, "Expected D3D11 vertex shader bytecode");
    return layout(shader.Get(), d.OutputParameters, false, result, reason);
}

bool eyeBuffer(ID3D11ShaderReflection* shader,bool material=false,bool history=true) {
    const UINT matrices=material ? 3u : 1u;
    const UINT size=material ? sizeof(MaterialTransform) : 64u;
    D3D11_SHADER_INPUT_BIND_DESC b{};
    if(material && history && (FAILED(shader->GetResourceBindingDescByName("liveDepth",&b)) ||
                    b.Type!=D3D_SIT_TEXTURE || b.Dimension!=D3D_SRV_DIMENSION_TEXTURE2D ||
                    b.BindPoint || b.BindCount!=1)) return false;
    if (FAILED(material ? shader->GetResourceBindingDescByName("Eye", &b) :
                           shader->GetResourceBindingDesc(0, &b)) || b.Type != D3D_SIT_CBUFFER ||
        b.BindPoint != 0 || b.BindCount != 1) return false;
    auto* buffer = shader->GetConstantBufferByIndex(0);
    D3D11_SHADER_BUFFER_DESC cb{};
    if (!buffer || FAILED(buffer->GetDesc(&cb)) || cb.Type != D3D_CT_CBUFFER ||
        cb.Size != size || cb.Variables != (material ? 4u : 1u)) return false;
    for(UINT i=0;i<matrices;++i) {
        auto* variable = buffer->GetVariableByIndex(i);
        auto* type = variable ? variable->GetType() : nullptr;
        D3D11_SHADER_TYPE_DESC t{};
        if(!type || FAILED(type->GetDesc(&t)) || t.Class != D3D_SVC_MATRIX_ROWS ||
           t.Type != D3D_SVT_FLOAT || t.Rows != 4 || t.Columns != 4 || t.Elements != 0) return false;
        D3D11_SHADER_VARIABLE_DESC desc{};
        if(FAILED(variable->GetDesc(&desc)) || desc.StartOffset!=64*i || desc.Size!=64) return false;
    }
    if(material) {
        auto* plane=buffer->GetVariableByIndex(matrices);
        auto* type=plane ? plane->GetType() : nullptr;
        D3D11_SHADER_TYPE_DESC t{};
        D3D11_SHADER_VARIABLE_DESC desc{};
        if(!type || FAILED(type->GetDesc(&t)) || t.Class!=D3D_SVC_VECTOR ||
           t.Type!=D3D_SVT_FLOAT || t.Rows!=1 || t.Columns!=4 || t.Elements ||
           FAILED(plane->GetDesc(&desc)) || desc.StartOffset!=offsetof(MaterialTransform,depth) ||
           desc.Size!=sizeof(MaterialTransform::depth)) return false;
    }
    return true;
}

bool verify(const Layout& vertex, const void* gs, std::size_t size, std::string* reason) {
    ComPtr<ID3D11ShaderReflection> shader;
    D3D11_SHADER_DESC d{};
    if (!reflect(gs, size, D3D11_SHVER_GEOMETRY_SHADER, shader, d) ||
        d.InputPrimitive != D3D_PRIMITIVE_TRIANGLE || d.GSOutputTopology != D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP ||
        d.GSMaxOutputVertexCount != 3 || d.cGSInstanceCount > 1 || d.OutputParameters != 1)
        return fail(reason, "Expected a position-only triangle geometry shader");
    if (d.BoundResources != 1 || d.ConstantBuffers != 1 || shader->GetNumInterfaceSlots() ||
        shader->GetRequiresFlags() || !eyeBuffer(shader.Get()))
        return fail(reason, "Expected a single row-major float4x4 at GS b0");
    Layout in, out;
    if (!layout(shader.Get(), d.InputParameters, true, in, reason) ||
        !layout(shader.Get(), d.OutputParameters, false, out, reason)) return false;
    if (out.position != 0 || in.fields != vertex.fields)
        return fail(reason, "VS output and GS input signatures differ");
    return true;
}
} // namespace

bool supportsMaterialInputs(const void* ps, std::size_t size) noexcept {
    ComPtr<ID3D11ShaderReflection> shader;
    D3D11_SHADER_DESC d{};
    if (!reflect(ps, size, D3D11_SHVER_PIXEL_SHADER, shader, d)) return false;
    // Input signatures survive reflection-data stripping. A PS normally
    // receives SV_PrimitiveID from the runtime. Inserting a GS requires
    // explicit forwarding, which this VS-signature-only pass cannot promise.
    for (UINT i = 0; i < d.InputParameters; ++i) {
        D3D11_SIGNATURE_PARAMETER_DESC p{};
        if (FAILED(shader->GetInputParameterDesc(i, &p)) || !p.SemanticName ||
            p.SystemValueType == D3D_NAME_PRIMITIVE_ID ||
            _stricmp(p.SemanticName, "SV_PrimitiveID") == 0) return false;
    }
    return true;
}

bool verifyShaderLink(const void* vs, std::size_t vsSize, const void* gs, std::size_t gsSize, std::string* reason) {
    if (reason) reason->clear();
    Layout vertex;
    return vertexLayout(vs, vsSize, vertex, reason) && verify(vertex, gs, gsSize, reason);
}

// Keep room for 256 novel signatures independently of the finite built-in
// table. Otherwise a long session repeatedly compiles everything past the
// old ceiling, including common layouts introduced by a later map.
static constexpr size_t maxLinks=256;
using MaterialUse=MaterialLinkCache::Use;
static std::string layoutKey(const Layout& vertex,MaterialUse use) {
    std::string key=use==MaterialUse::CurrentOnly ? "live|" : "history|";
    for(const auto& f:vertex.fields)
        key+=f.semantic+":"+f.type+":"+std::to_string(f.slot)+":"+std::to_string(f.mask)+"|";
    return key;
}

std::string MaterialLinkCache::interfaceOf(const void* data,std::size_t size) {
    Layout vertex;
    if(!vertexLayout(data,size,vertex,nullptr)) return {};
    return layoutKey(vertex,Use::CurrentOnly);
}

static bool checkMaterial(const Layout& vertex,ID3DBlob* code,bool history,std::string* reason) {
    ComPtr<ID3D11ShaderReflection> gs;
    D3D11_SHADER_DESC desc{};
    Layout in, result;
    if(!reflect(code->GetBufferPointer(),code->GetBufferSize(),D3D11_SHVER_GEOMETRY_SHADER,gs,desc) ||
       desc.BoundResources!=(history?2u:1u) || !eyeBuffer(gs.Get(),true,history) ||
       !layout(gs.Get(),desc.InputParameters,true,in,reason) ||
       !layout(gs.Get(),desc.OutputParameters,false,result,reason) ||
       in.fields!=vertex.fields || result.fields!=vertex.fields) return fail(reason,"Material signature changed");
    return true;
}

#ifdef GW2VR_MATERIAL_PROGRAMS
static const materials::Program* findProgram(const std::string& key) {
    const auto& programs=materials::programs;
    const auto it=std::lower_bound(std::begin(programs),std::end(programs),std::string_view(key),
        [](const auto& item,std::string_view k){return item.key<k;});
    return it!=std::end(programs) && it->key==key ? it : nullptr;
}
#endif
static bool takePrimed(MaterialPrimer* primer,const std::string& key,ShaderLink& out);

// Lookup is on the full reflected interface and use, never a heuristic
// material category. Revalidate even exact hits before publishing. A new
// layout, any validation failure, or a build without the table takes the
// same dynamic compiler path as before.
static bool readProgram(const Layout& vertex,const std::string& key,MaterialUse use,ShaderLink& out) {
#ifdef GW2VR_MATERIAL_PROGRAMS
    const auto it=findProgram(key);
    if(!it) return false;
    ComPtr<ID3DBlob> code;
    if(FAILED(D3DCreateBlob(it->size,&code)) || !code) return false;
    std::memcpy(code->GetBufferPointer(),it->data,it->size);
    if(!checkMaterial(vertex,code.Get(),use==MaterialUse::History,nullptr)) return false;
    out.bytecode=std::move(code);
    out.positionRegister=vertex.position;
    return true;
#else
    (void)vertex; (void)key; (void)use; (void)out;
    return false;
#endif
}

static bool buildLink(const void* vs, std::size_t size, ShaderLink& out, std::string* reason, bool material,
                      std::unordered_map<std::string,ShaderLink>* cache=nullptr,
                      MaterialUse use=MaterialUse::History,std::size_t* builtIn=nullptr,MaterialPrimer* primer=nullptr) {
    out = {};
    if (reason) reason->clear();
    Layout vertex;
    if (!vertexLayout(vs, size, vertex, reason)) return false;
    // The generated HLSL depends on the ordered fields. Its validation
    // also depends on the exact register packing. Reflect every incoming
    // signature before attempting a lookup and cache successful links only.
    std::string key;
    if(cache) {
        key=layoutKey(vertex,use);
        if(auto it=cache->find(key);it!=cache->end()) {
            out=it->second;
            return true;
        }
        if(material && builtIn && readProgram(vertex,key,use,out)) {
            cache->emplace(std::move(key),out);
            ++*builtIn;
            return true;
        }
        if(material && primer && cache->size()<maxLinks+(builtIn?*builtIn:0) && takePrimed(primer,key,out)) {
            cache->emplace(std::move(key),out);
            return true;
        }
    }
    std::string source = "struct Vertex {\n";
    for (size_t i = 0; i < vertex.fields.size(); ++i) {
        const auto& f = vertex.fields[i];
        source += f.type + (f.slot == vertex.position ? " pos" : " attr" + std::to_string(i)) +
                  " : " + f.semantic + ";\n";
    }
    source += R"(
        };
        struct Raster { float4 pos : SV_Position; };
        cbuffer Eye : register(b0) { row_major float4x4 clipTransform; };
        [maxvertexcount(3)]
        void main(triangle Vertex src[3], inout TriangleStream<Raster> stream) {
            [unroll] for (int i = 0; i < 3; ++i) {
                Raster v;
                v.pos = mul(src[i].pos, clipTransform);
                stream.Append(v);
            }
        }
    )";
    if(material) {
        source.erase(source.find("struct Raster"));
        source += R"(
            cbuffer Eye : register(b0) {
                row_major float4x4 clipTransform;
                row_major float4x4 toAvatar;
                row_major float4x4 toPrimary;
                float4 depthParams;
            };
            #ifndef CURRENT_ONLY
            Texture2D<float> liveDepth : register(t0);
            // Historical positions are expressed in the current desktop
            // camera, with x and y already divided by the lens tangents.
            // This test is shared by both eyes. No screen-space colour is
            // ever stretched into a gap, and there is no depth bias.
            bool insideSource(float3 p) {
                return all(abs(p.xy)<p.z*.999);
            }
            bool occupied(float3 p) {
                uint w,h;
                liveDepth.GetDimensions(w,h);
                float2 uv=p.xy/p.z*float2(.5,-.5)+.5;
                float z=liveDepth.Load(int3(uv*float2(w,h),0));
                // Native eye and source reference both store 0.08 / metres.
                // Limit agreement to a thin band around the actual surface.
                float band=clamp(.0025*p.z,.006,.075);
                return z>0 && abs(p.z*z-.08)<=z*band;
            }
            // The game shows something farther here, or sky: nothing stands
            // at this place any more. The other side of the same band.
            bool vacant(float3 p) {
                uint w,h;
                liveDepth.GetDimensions(w,h);
                float2 uv=p.xy/p.z*float2(.5,-.5)+.5;
                float z=liveDepth.Load(int3(uv*float2(w,h),0));
                float band=clamp(.0025*p.z,.006,.075);
                return p.z*z<.08-z*band;
            }
            // Kept scenery the game no longer draws. What a wall hides from
            // the game's camera stays. Where every point of the triangle
            // that lies in the game's picture is seen to be empty, it goes.
            bool removed(float4 pa,float4 pb,float4 pc) {
                float3 a=mul(float4(pa.xyw,1),toPrimary).xyz;
                float3 b=mul(float4(pb.xyw,1),toPrimary).xyz;
                float3 c=mul(float4(pc.xyw,1),toPrimary).xyz;
                float3 m=(a+b+c)/3;
                float3 at[4]={m,lerp(m,a,.75),lerp(m,b,.75),lerp(m,c,.75)};
                uint seen=0;
                [unroll] for(int i=0;i<4;++i) if(insideSource(at[i])) {
                    if(!vacant(at[i])) return false;
                    ++seen;
                }
                return seen>0;
            }
            bool currentSurface(float4 pa,float4 pb,float4 pc) {
                float3 a=mul(float4(pa.xyw,1),toPrimary).xyz;
                float3 b=mul(float4(pb.xyw,1),toPrimary).xyz;
                float3 c=mul(float4(pc.xyw,1),toPrimary).xyz;
                bool covered=false;
                [branch] if(insideSource(a) && insideSource(b) && insideSource(c)) {
                    float3 center=(a+b+c)/3;
                    // Leave partially covered, disoccluded and boundary triangles
                    // available. Never reject an entire draw from one depth tap.
                    [branch] if(occupied(center))
                        covered=occupied(lerp(center,a,.75)) && occupied(lerp(center,b,.75)) &&
                                occupied(lerp(center,c,.75));
                }
                return covered;
            }
            // A rigid weapon can have the same declaration as scenery.
            // Test the original capture, before applying head pose or IPD.
            bool nearPlayer(float3 p) {
                return p.y>.18 && p.y<4.8 && dot(p.xz,p.xz)<4;
            }
            bool smallEdge(float3 a,float3 b) {
                return dot(a-b,a-b)<4.84;
            }
            // Clip both eyes independently in homogeneous coordinates.
            // Keep uncertain triangles for the fixed-function rasterizer,
            // including any back face crossing a clip boundary.
            bool invisible(float4 a,float4 b,float4 c) {
                float4 sides=max(max(a.wwww+float4(a.xy,-a.xy),b.wwww+float4(b.xy,-b.xy)),
                                 c.wwww+float4(c.xy,-c.xy));
                float guard=max(max(abs(a.w),abs(b.w)),abs(c.w))*.0001+.0001;
                if(any(sides < -guard)) return true;
                float threshold=toPrimary._14;
                if(threshold==0 || min(min(a.w,b.w),c.w)<=0) return false;
                float2 p=a.xy/a.w,q=b.xy/b.w,r=c.xy/c.w;
                bool interior=all(max(abs(p),max(abs(q),abs(r)))<.999) &&
                    a.z>0 && b.z>0 && c.z>0 && a.z<a.w && b.z<b.w && c.z<c.w;
                float2 u=q-p,v=r-p;
                float area=u.x*v.y-u.y*v.x;
                // The viewport reverses Y. The CPU supplies the winding to
                // reject and a bound on subpixel snapping in either axis.
                float len=dot(abs(u)+abs(v),float2(1,1));
                return interior && area*sign(threshold)>abs(threshold)*(len+8*abs(threshold));
            }
            #endif
            [maxvertexcount(3)]
            void main(triangle Vertex src[3], inout TriangleStream<Vertex> stream) {
                // A triangle pinned to the far clip plane is directional
                // scenery. The sky channel has already integrated it in the
                // game's colour order. Check all three source vertices before
                // the eye transform. Mixed-depth geometry is never rejected.
                [branch] if(depthParams.x>0) {
                    float3 z=float3(src[0].pos.z,src[1].pos.z,src[2].pos.z);
                    float3 w=float3(src[0].pos.w,src[1].pos.w,src[2].pos.w);
                    // Also with a corner beside or behind the game's camera. One
                    // half of a sky quad used to pass this way, and the sky
                    // ended in a straight line along its diagonal. No finite
                    // surface fits: near the camera z keeps its offset.
                    if(any(w!=0) && all(abs(z-w*depthParams.x)<=abs(w)*depthParams.y)) return;
                }
                float4 projected[3];
                [unroll] for (int i=0;i<3;++i) {
                    float4 position=src[i].pos;
                    // Reconstruct the homogeneous coordinate once, before
                    // applying the boom translation. For finite points its
                    // known value is one. Preserve directions and custom
                    // depths outside the rounding interval of z=A*w+B.
                    if(depthParams.w!=0) {
                        float expected=depthParams.z*position.w;
                        float offset=position.z-expected;
                        float error=5.e-7*(abs(expected)+abs(position.z)+abs(depthParams.w));
                        position.z=abs(offset-depthParams.w)<=error ? 1 : offset/depthParams.w;
                    }
                    projected[i]=mul(position,clipTransform);
                }
                #ifndef CURRENT_ONLY
                [branch] if(toPrimary._24!=0) {
                    if(invisible(projected[0],projected[1],projected[2])) return;
                }
                [branch] if(toPrimary._44!=0) {
                    if(currentSurface(src[0].pos,src[1].pos,src[2].pos)) return;
                    [branch] if(toPrimary._34!=0) {
                        if(removed(src[0].pos,src[1].pos,src[2].pos)) return;
                    }
                }
                [branch] if(toAvatar._44!=0) {
                    float3 a=mul(float4(src[0].pos.xyw,1),toAvatar).xyz;
                    [branch] if(nearPlayer(a)) {
                        float3 b=mul(float4(src[1].pos.xyw,1),toAvatar).xyz;
                        float3 c=mul(float4(src[2].pos.xyw,1),toAvatar).xyz;
                        // Leave the floor and broad terrain/wall spans intact.
                        if(nearPlayer(b) && nearPlayer(c) && smallEdge(a,b) &&
                           smallEdge(b,c) && smallEdge(c,a)) return;
                    }
                }
                #endif
                [unroll] for (int i = 0; i < 3; ++i) {
                    Vertex v=src[i];
                    v.pos=projected[i];
                    stream.Append(v);
                }
            }
        )";
    }
    ComPtr<ID3DBlob> code;
    const bool history=use==MaterialUse::History;
    const D3D_SHADER_MACRO live[]={{"CURRENT_ONLY","1"},{nullptr,nullptr}};
    if (FAILED(D3DCompile(source.data(), source.size(), nullptr, history ? nullptr:live, nullptr, "main", "gs_5_0",
                          D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, nullptr)))
        return fail(reason, "Could not compile a geometry shader for this layout");
    // HLSL can pack adjacent fields into different components. Verify actual
    // registers and component masks before returning anything to the caller.
    if(material) {
        if(!checkMaterial(vertex,code.Get(),history,reason)) return false;
    } else if (!verify(vertex, code->GetBufferPointer(), code->GetBufferSize(), reason)) return false;
    out.bytecode = code;
    out.positionRegister = vertex.position;
    if(cache && cache->size()<maxLinks+(builtIn ? *builtIn : 0)) cache->emplace(std::move(key),out);
    return true;
}
// One CPU worker per opt-in headset session. No device or COM objects
// from the game enter its result table. The display never waits for work.
class MaterialPrimer {
    std::shared_ptr<MaterialSources> source_;
    bool stop_{}; // protected by source_->mutex_
    std::mutex readyLock_;
    std::unordered_map<std::string,ShaderLink> ready_;
    std::atomic<size_t> examined_{},attempted_{},readyCount_{};
    size_t taken_{}; // one scene builder
    std::thread worker_;

    bool stopping() {
        std::lock_guard lock(source_->mutex_);
        return stop_;
    }
    static bool supplied(const std::string& key) {
#ifdef GW2VR_MATERIAL_PROGRAMS
        return findProgram(key)!=nullptr;
#else
        (void)key;
        return false;
#endif
    }
    void run() noexcept {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        try {
            size_t cursor=0;
            std::unordered_set<std::string> visited;
            for(;;) {
                std::shared_ptr<const MaterialSources::Code> source;
                {
                    std::unique_lock lock(source_->mutex_);
                    source_->changed_.wait(lock,[&]{return stop_ || cursor<source_->used_;});
                    if(stop_) return;
                    source=source_->entries_[cursor++].lock();
                }
                Layout vertex;
                if(source && vertexLayout(source->data(),source->size(),vertex,nullptr)) {
                    for(const auto use:{MaterialUse::CurrentOnly,MaterialUse::History}) {
                        auto key=layoutKey(vertex,use);
                        if(supplied(key) || visited.count(key)) continue;
                        if(visited.size()>=maxLinks || stopping()) return;
                        visited.insert(key);
                        ++attempted_;
                        ShaderLink link;
                        if(!buildLink(source->data(),source->size(),link,nullptr,true,nullptr,use)) continue;
                        {
                            std::lock_guard lock(readyLock_);
                            ready_.emplace(std::move(key),std::move(link));
                        }
                        ++readyCount_;
                    }
                }
                examined_=cursor;
            }
        } catch(...) {} // optional speculative work only
    }
public:
    explicit MaterialPrimer(std::shared_ptr<MaterialSources> source) :
        source_(std::move(source)), worker_([this]{run();}) {}
    ~MaterialPrimer() {
        {
            std::lock_guard lock(source_->mutex_);
            stop_=true;
        }
        source_->changed_.notify_all();
        worker_.join();
    }
    bool follows(const std::shared_ptr<MaterialSources>& source) const noexcept {
        return source_==source;
    }
    MaterialLinkCache::Ahead report() const noexcept {
        return {examined_.load(),attempted_.load(),readyCount_.load(),taken_};
    }
    bool take(const std::string& key,ShaderLink& out) {
        if(!readyCount_.load(std::memory_order_relaxed)) return false;
        std::unique_lock lock(readyLock_,std::try_to_lock);
        if(!lock) return false;
        auto it=ready_.find(key);
        if(it==ready_.end()) return false;
        // Every entry passed checkMaterial at creation. The builder
        // independently reflects the new VS and matches the exact key.
        out=it->second;
        ++taken_;
        return true;
    }
};

void MaterialLinkCache::watch(const std::shared_ptr<MaterialSources>& source) noexcept {
    if(!source || !useLibrary_ || (primer_ && primer_->follows(source))) return;
    try {primer_=std::make_shared<MaterialPrimer>(source);}
    catch(...) {} // Demand compilation is always available.
}

MaterialLinkCache::Ahead MaterialLinkCache::ahead() const noexcept {
    return primer_ ? primer_->report() : Ahead{};
}

static bool takePrimed(MaterialPrimer* primer,const std::string& key,ShaderLink& out) {
    return primer->take(key,out);
}
bool buildShaderLink(const void* vs,std::size_t size,ShaderLink& out,std::string* reason) {
    return buildLink(vs,size,out,reason,false);
}
bool buildMaterialLink(const void* vs,std::size_t size,ShaderLink& out,std::string* reason) {
    return buildLink(vs,size,out,reason,true);
}
bool PositionLinkCache::get(const void* vs,std::size_t size,ShaderLink& out) {
    return buildLink(vs,size,out,nullptr,false,&links_);
}
std::size_t MaterialLinkCache::prepare(const std::vector<Source>& sources) noexcept {
    const size_t initial=links_.size();
    if(sources.empty()) return 0;
    try {
        // Reflect and deduplicate on the owner. Each worker only touches
        // its own result and the immutable source snapshot. All workers
        // join before publication, even when a launch or allocation fails.
        struct Job {Source vs;std::string key;ShaderLink result;};
        std::vector<Job> jobs;
        std::unordered_set<std::string> pending;
        for(const auto& vs:sources) {
            Layout v;
            if(!vertexLayout(vs.data,vs.size,v,nullptr)) continue;
            auto key=layoutKey(v,vs.use);
            if(links_.count(key) || pending.count(key)) continue;
            ShaderLink ready;
            if(useLibrary_ && readProgram(v,key,vs.use,ready)) {
                links_.emplace(std::move(key),std::move(ready));
                ++reused_;
                continue;
            }
            if(links_.size()+jobs.size()>=maxLinks+reused_) continue;
            if(primer_ && primer_->take(key,ready)) {
                links_.emplace(std::move(key),std::move(ready));
                continue;
            }
            pending.insert(key);
            jobs.push_back({vs,std::move(key),{}});
        }
        if(jobs.empty()) return links_.size()-initial;
        std::atomic<size_t> next{};
        auto compile=[&]() noexcept {
            for(;;) {
                const size_t n=next.fetch_add(1,std::memory_order_relaxed);
                if(n>=jobs.size()) break;
                auto& job=jobs[n];
                try {
                    ShaderLink link;
                    if(buildLink(job.vs.data,job.vs.size,link,nullptr,true,nullptr,job.vs.use))
                        job.result=std::move(link);
                } catch(...) {} // regular prepare path can retry this job
            }
        };
        // Use the existing builder plus at most three helpers, leaving
        // headroom for the game, capture worker and both eye submissions.
        const auto workers=std::min<size_t>(jobs.size(),
            std::clamp(std::thread::hardware_concurrency()/3u,1u,4u));
        std::array<std::future<void>,3> helpers;
        for(size_t i=1;i<workers;++i) {
            try {helpers[i-1]=std::async(std::launch::async,compile);}
            catch(...) {break;}
        }
        compile();
        for(auto& h:helpers) if(h.valid()) h.get();
        for(auto& j:jobs) if(j.result.bytecode)
            links_.emplace(std::move(j.key),std::move(j.result));
    } catch(...) {} // prewarming is optional
    return links_.size()-initial;
}
bool MaterialLinkCache::get(const void* vs,std::size_t size,ShaderLink& out,Use use) {
    return buildLink(vs,size,out,nullptr,true,&links_,use,useLibrary_ ? &reused_ : nullptr,primer_.get());
}
} // namespace vr
