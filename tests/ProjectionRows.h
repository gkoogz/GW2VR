#pragma once
#include "Observer.h"
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vr {
// Recognize a straight-line vertex program whose only use of four
// consecutive constants is SV_Position = matrix * float4(point,1).
// Unrecognized instructions, indirect reads and non-points keep the
// original post-VS geometry projection. No game program is rewritten.
struct ProjectionRows {
    unsigned first{},count{};
    // Optional proof of the local-to-world rows feeding SV_Position.
    // A missing proof does not invalidate the camera projection.
    static constexpr unsigned absent=64;
    unsigned object=absent;
    bool placed() const noexcept {
        return count<=64 && object<absent && object+3<=count && first<absent && first+4<=count &&
               (object+3<=first || first+4<=object);
    }
    explicit operator bool() const noexcept {return count!=0;}
    static ProjectionRows inspect(const void* code,size_t size) noexcept {
        if(!code || !size || size>256*1024) return {};
        Microsoft::WRL::ComPtr<ID3DBlob> text;
        if(FAILED(D3DDisassemble(code,size,D3D_DISASM_PRINT_HEX_LITERALS,nullptr,&text)) || !text) return {};
        return parse({static_cast<const char*>(text->GetBufferPointer()),text->GetBufferSize()});
    }
    static ProjectionRows parse(std::string_view text) noexcept {
        using Line=std::string_view;
        auto consume=[](Line& s,Line part) {
            if(s.substr(0,part.size())!=part) return false;
            s.remove_prefix(part.size());
            return true;
        };
        auto number=[](Line& s,unsigned& n,unsigned limit) {
            auto p=std::from_chars(s.data(),s.data()+s.size(),n);
            if(p.ec!=std::errc{} || n>=limit) return false;
            s.remove_prefix(size_t(p.ptr-s.data()));
            return true;
        };
        std::array<bool,128> point{};
        std::array<unsigned,128> basis;
        basis.fill(absent);
        unsigned object=absent;
        // Recognise consecutive X/Y/Z dot products of one point. Remember
        // the result only until the next write to its spatial components.
        unsigned component=0,to=0,from=0,matrix=0;
        std::array<unsigned,64> uses{};
        unsigned output=32,input=0,first=0,rows=0,size=0;
        bool shader=false,done=false,texture=false,sampler=false,sampled=false;
        while(!text.empty()) {
            auto end=text.find('\n');
            Line s=text.substr(0,end);
            text.remove_prefix(end==Line::npos?text.size():end+1);
            while(!s.empty() && (s.back()=='\r' || s.back()==' ')) s.remove_suffix(1);
            if(s.empty() || s.find("//")==0 || (s.size()==1 && s[0]==0)) continue;
            if(done) return {};
            if(!shader) {
                if(s!="vs_5_0") return {};
                shader=true;
                continue;
            }
            if(consume(s,"dcl_constantbuffer CB0[") || consume(s,"dcl_constantbuffer cb0[")) {
                if(size || !number(s,size,65) || size<4 || s!="], immediateIndexed") return {};
                continue;
            }
            if(consume(s,"dcl_output_siv o")) {
                if(output!=32 || !number(s,output,32) || s!=".xyzw, position") return {};
                continue;
            }
            // A displacement field may move the point before projection.
            // Its reads still have one destination. Track writes to w and
            // all uses of the camera rows exactly as for arithmetic.
            if(consume(s,"dcl_resource_texture2d (float,float,float,float) t")) {
                unsigned slot;
                if(texture || !number(s,slot,16) || !s.empty()) return {};
                texture=true;continue;
            }
            if(consume(s,"dcl_sampler s")) {
                unsigned slot;
                if(sampler || !number(s,slot,16) || s!=", mode_default") return {};
                sampler=true;continue;
            }
            if(s.find("dcl_input ")==0 || s.find("dcl_output ")==0 ||
               s.find("dcl_temps ")==0 || s.find("dcl_globalFlags ")==0) continue;
            if(s=="ret") {
                if(rows!=4 || first+4>size || (texture||sampler)!=sampled) return {};
                for(unsigned j=first;j<first+4;++j) if(uses[j]!=1) return {};
                done=true;
                continue;
            }
            if(output==32 || !size) return {};
            const auto split=s.find(' ');
            if(split==Line::npos) return {};
            const auto op=s.substr(0,split);
            // All accepted operations have one destination and no control flow.
            const bool sample=op=="sample_l_indexable(texture2d)(float,float,float,float)";
            if(sample) {
                if(!texture || !sampler) return {};
                sampled=true;
            }
            if(op!="mov" && op!="dp4" && op!="dp3" && op!="mad" && op!="mul" &&
               op!="add" && op!="min" && op!="max" && op!="sqrt" && op!="rsq" &&
               op!="div" && op!="exp" && op!="lt" && op!="ne" && op!="frc" &&
               op!="movc" && op!="itof" && op!="dp2" && !sample) return {};
            s.remove_prefix(split+1);
            auto read=s;
            while(true) {
                const auto at=read.find("cb");
                if(at==Line::npos) break;
                // PRINT_HEX_LITERALS can put "cb" inside a float. Skip
                // only complete literal words. Later operands still have
                // to pass the buffer, indexing and use-count checks.
                const auto hex=read.find("0x");
                if(hex<at) {
                    read.remove_prefix(hex+2);
                    if(read.size()<8 || read.substr(0,8).find_first_not_of("0123456789abcdefABCDEF")!=Line::npos)
                        return {};
                    read.remove_prefix(8);
                    continue;
                }
                read.remove_prefix(at);
                unsigned id;
                if(!consume(read,"cb0[") || !number(read,id,size) || !consume(read,"]")) return {};
                ++uses[id];
            }
            const bool temp=consume(s,"r");
            unsigned dest;
            if((!temp && !consume(s,"o")) || !number(s,dest,temp?128:32) || !consume(s,".")) return {};
            auto comma=s.find(", ");
            if(comma==Line::npos) return {};
            const auto mask=s.substr(0,comma);
            s.remove_prefix(comma+2);
            if(!temp && dest==output) {
                unsigned src,slot;
                if(rows>=4 || op!="dp4" || mask.size()!=1 || mask.front()!="xyzw"[rows] ||
                   !consume(s,"r") || !number(s,src,128) || !point[src] ||
                   !consume(s,".xyzw, cb0[") || !number(s,slot,size) || s!="].xyzw") return {};
                if(!rows) {input=src;first=slot;object=basis[src];}
                if(src!=input || slot!=first+rows) return {};
                ++rows;
            } else {
                if(rows && rows<4) return {};
                if(temp && mask.find_first_of("xyz")!=Line::npos) basis[dest]=absent;
                Line args=s;
                unsigned src,slot;
                if(temp && op=="dp4" && mask.size()==1 && consume(args,"r") &&
                   number(args,src,128) && src!=dest && point[src] && consume(args,".xyzw, cb0[") &&
                   number(args,slot,size) && args=="].xyzw") {
                    if(mask=="x") {component=1;to=dest;from=src;matrix=slot;}
                    else if(component && mask.front()=="xyz"[component] && dest==to &&
                            from==src && slot==matrix+component) {
                        if(++component==3) {basis[dest]=matrix;component=0;}
                    } else component=0;
                } else component=0;
                if(temp && mask.find('w')!=Line::npos)
                    point[dest]=op=="mov" && ((mask=="w" && s=="l(0x3f800000)") ||
                                  (mask=="zw" && s=="l(0x00000000,0x00000000,0x00000000,0x3f800000)"));
            }
        }
        return done ? ProjectionRows{first,size,object} : ProjectionRows{};
    }
};

// Per-scene private copies for a single calibrated perspective. Each
// binding is a 256-byte aligned range, like the regular packed constants.
// Render-time upload is a single write per view, never a readback.
class ProjectionPage {
    using Matrix=std::array<float,16>;
    struct Entry { unsigned offset; Matrix matrix; unsigned start,length; };
    std::vector<uint8_t> bytes_;
    std::vector<Entry> entries_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> buffer_;
    unsigned capacity_{};
    ClipSource source_{};
    bool enabled_{};
    // ConstantPage already compared the source constants byte for byte.
    // Different programs can give the same block a different camera layout.
    std::unordered_map<uint64_t,UINT> ranges_;
    bool same(const ClipSource& c) const noexcept {
        return source_.zScale==c.zScale && source_.zBias==c.zBias &&
               source_.unitsPerMeter==c.unitsPerMeter && source_.lens.tanX==c.lens.tanX &&
               source_.lens.tanY==c.lens.tanY;
    }
public:
    struct Range { UINT first{},count{},entry{}; };
    // The animation feed includes rigid scenery until enough parallax
    // proves it stationary. If the actual VS input didn't change we can
    // keep using the exact same projection for colour and surface normals.
    // upload() overwrites the projection rows; those original bytes live
    // in Entry. Compare the full declared block except alignment padding.
    bool unchanged(Range r,const uint8_t* data,size_t length) const noexcept {
        if(!data || !r.count || r.entry>=size()) return false;
        const auto& e=entries_[r.entry];
        if(length<e.length || e.start/16!=r.first || ((e.length+255u)&~255u)/16!=r.count) return false;
        const auto before=e.offset-e.start;
        const auto end=before+sizeof(e.matrix);
        return !std::memcmp(data+before,e.matrix.data(),sizeof(e.matrix)) &&
               !std::memcmp(data,bytes_.data()+e.start,before) &&
               !std::memcmp(data+end,bytes_.data()+e.start+end,e.length-end);
    }
    static constexpr unsigned limit=2u<<20;
    void reset(bool enabled) noexcept {
        entries_.clear();
        ranges_.clear();
        bytes_.clear();
        source_={};
        enabled_=enabled;
    }
    unsigned size() const noexcept {return unsigned(entries_.size());}
    unsigned bytes() const noexcept {return unsigned(bytes_.size());}
    static bool pointProjection(const Matrix& matrix,const ClipSource& c) noexcept {
        // Validate the original projection's depth rows, including its
        // translation. A shaped clip plane or a different depth law must
        // continue to use the geometry shader.
        if(!c.valid()) return false;
        for(float v:matrix) if(!std::isfinite(v) || std::abs(v)>1.e7f) return false;
        // The published depth law is a fit to many rounded clip points.
        // Check that this matrix has the same slope, then check that its
        // Z and W directions are parallel independently of that fit.
        unsigned axis=0;
        for(unsigned i=1;i<3;++i)
            if(std::abs(matrix[12+i])>std::abs(matrix[12+axis])) axis=i;
        if(matrix[12+axis]==0) return false;
        const double slope=double(matrix[8+axis])/matrix[12+axis];
        if(std::abs(slope-c.zScale)>16*std::numeric_limits<float>::epsilon()*std::abs(c.zScale))
            return false;
        for(unsigned i=0;i<4;++i) {
            const double z=matrix[8+i],a=matrix[12+i]*slope,b=i==3?double(c.zBias):0;
            // Intercept uncertainty scales with B, not the distance of
            // the world origin from this heading's camera plane. Allow
            // one tenth of the homogeneous error accepted by calibration
            // for translation only. Keep the strict directional test.
            const double roundoff=4.e-7*(std::abs(z)+std::abs(a)+std::abs(b));
            if(std::abs(z-a-b)>roundoff+.0002*std::abs(b)) return false;
        }
        return true;
    }
    Range add(const ProjectionRows& rows,const std::vector<uint8_t>& constants,const ClipSource& c,
              UINT packedStart) noexcept try {
        if(!enabled_ || !rows || rows.count>64 || rows.count<4 || rows.first>rows.count-4 ||
           constants.size()<16u*rows.count || (constants.size()&15u) || (!entries_.empty() && !same(c))) return {};
        const UINT length=(16u*rows.count+255u)&~255u;
        const uint64_t key=(uint64_t(packedStart)<<16)|(rows.count<<8)|rows.first;
        if(auto i=ranges_.find(key);i!=ranges_.end()) return {entries_[i->second].start/16,length/16,i->second};
        Matrix m{};
        const unsigned offset=16*rows.first;
        std::memcpy(m.data(),constants.data()+offset,sizeof(m));
        if(!pointProjection(m,c)) return {};
        const UINT first=bytes();
        if(length>limit-first) return {};
        bytes_.resize(first+length);
        std::memcpy(bytes_.data()+first,constants.data(),16u*rows.count);
        const auto id=size();
        entries_.push_back({first+offset,m,first,16u*rows.count});
        ranges_.emplace(key,id);
        source_=c;
        return {first/16,length/16,id};
    } catch(...) {
        reset(false);
        return {};
    }
    void reserve(ID3D11Device* device) noexcept {
        if(!device || !size() || (buffer_ && capacity_>=bytes())) return;
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=(bytes()+65535u)&~65535u;
        d.Usage=D3D11_USAGE_DYNAMIC;
        d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        if(FAILED(device->CreateBuffer(&d,nullptr,buffer_.ReleaseAndGetAddressOf()))) {capacity_=0;return;}
        capacity_=d.ByteWidth;
    }
    static Matrix compose(const Matrix& rows,const float* transform) noexcept {
        // Rows are dot products in CB0. The eye transform is row-major
        // with clip * transform. For ordinary points use exactly 1 in
        // the homogeneous term, avoiding cancellation in (z-a*w)/b.
        Matrix result;
        for(unsigned j=0;j<4;++j) for(unsigned k=0;k<4;++k) {
            const double z=k==3?1.:0.;
            result[j*4+k]=float(double(rows[k])*transform[j]+double(rows[4+k])*transform[4+j]+
                               z*transform[8+j]+double(rows[12+k])*transform[12+j]);
        }
        return result;
    }
    ID3D11Buffer* upload(ID3D11DeviceContext* ctx,const Eye& eye) noexcept {
        if(!ctx || !size() || !buffer_ || capacity_<bytes()) return nullptr;
        float transform[16];
        if(!eyePointMatrix(source_,eye,transform)) return nullptr;
        Matrix current{};
        const Matrix* last=nullptr;
        for(const auto& e:entries_) {
            // Many objects share the camera, with object transforms and
            // material parameters elsewhere in the block.
            if(!last || std::memcmp(last,&e.matrix,sizeof(e.matrix))) {
                current=compose(e.matrix,transform);
                for(float v:current) if(!std::isfinite(v)) return nullptr;
                last=&e.matrix;
            }
            std::memcpy(bytes_.data()+e.offset,current.data(),sizeof(current));
        }
        D3D11_MAPPED_SUBRESOURCE out{};
        if(FAILED(ctx->Map(buffer_.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&out))) return nullptr;
        std::memcpy(out.pData,bytes_.data(),bytes_.size());
        ctx->Unmap(buffer_.Get(),0);
        return buffer_.Get();
    }
};
} // namespace vr
