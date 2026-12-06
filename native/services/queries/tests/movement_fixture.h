// SPDX-License-Identifier: MIT
#pragma once
// Reflected, deliberately synthetic layouts for native movement tests. Every leaf has a shifted offset; enum values
// are renumbered. No generated game record or hardcoded game offset is used by either service or fixture.
#include <map>
#include <algorithm>
#include <cstdio>
#include <memory>
#include <tuple>
#include <vector>
#include <string>
#include <cstring>
#include <functional>
#include "services/kiln_types.h"
#include "services/kiln_world.h"
#include "services/kiln_gate.h"

namespace motion_fixture {
struct Type;
struct Field { std::string name; size_t offset; Type* type; };
struct Type { std::string name; uint32_t bytes=8192, kind=KILN_TYPE_STRUCT, count=0, next=32; Type* inner=nullptr;
    std::vector<Field> fields; std::vector<std::pair<std::string,int64_t>> values; };
struct Fixture {
    static inline Fixture* current=nullptr;
    std::map<std::string,std::unique_ptr<Type>> types;
    std::map<std::string,uint32_t> hashes;
    std::map<uint32_t,std::string> components;
    std::map<std::tuple<uint32_t,std::string,bool>,std::vector<uint8_t>> records;
    std::map<uint32_t,uint32_t> generations;
    KilnTypesApi api{}; KilnWorldApi world{}; KilnGateApi gate{};
    std::vector<std::tuple<KilnOwner,uintptr_t,uint32_t,uint64_t>> writes;
    bool tick=true, commands=true; KilnOwner revoked=0; int fail_write=-1;
    Type* type(const std::string& name,uint32_t size=8192,uint32_t kind=KILN_TYPE_STRUCT) {
        auto& p=types[name]; if(!p) {p=std::make_unique<Type>();p->name=name;p->bytes=size;p->kind=kind;} return p.get();
    }
    uint32_t hash(const std::string& name) {
        auto [it,newly]=hashes.try_emplace(name,static_cast<uint32_t>(hashes.size()+1)); if(newly) components[it->second]=name; return it->second;
    }
    void present(uint32_t entity,const std::string& comp,bool tpl=false) { records.try_emplace({entity,comp,tpl},8192,0); generations.try_emplace(entity,1); hash(comp); }
    std::pair<Type*,size_t> leaf(const std::string& comp,const std::string& path,uint32_t bytes) {
        auto* root=type("keen::ecs::"+comp); auto* cur=root; size_t pos=0;
        while(true) {
            const auto dot=path.find('.',pos); const std::string name=path.substr(pos,dot==std::string::npos ? dot : dot-pos);
            auto it=std::find_if(cur->fields.begin(),cur->fields.end(),[&](auto& f){return f.name==name;});
            if(it==cur->fields.end()) {
                const bool last=dot==std::string::npos;
                Type* child=type(last ? "bytes"+std::to_string(bytes) : cur->name+"."+name,last ? bytes : 8192,last ? KILN_TYPE_U8 : KILN_TYPE_STRUCT);
                const size_t off=last ? root->next : 0; if(last) root->next+=32;
                cur->fields.push_back({name,off,child}); it=std::prev(cur->fields.end());
            }
            if(dot==std::string::npos) return {root,it->offset};
            cur=it->type;pos=dot+1;
        }
    }
    template<class T> void set(uint32_t e,const std::string& comp,const std::string& path,T value,bool tpl=false) {
        present(e,comp,tpl); const auto [root,off]=leaf(comp,path,sizeof value); (void)root;
        std::memcpy(records.at({e,comp,tpl}).data()+off,&value,sizeof value);
    }
    void enumeration(const std::string& name,std::vector<std::pair<std::string,int64_t>> values) {
        auto* t=type(name,1,KILN_TYPE_ENUM); t->values=std::move(values);
    }
    void array(const std::string& comp,const std::string& field,const std::string& element,uint32_t stride,uint32_t count,
               std::vector<Field> fields) {
        auto* el=type(element,stride);el->fields=std::move(fields);
        auto* arr=type(comp+" array",stride*count,KILN_TYPE_STATIC_ARRAY);arr->inner=el;arr->count=count;
        auto* root=type("keen::ecs::"+comp);root->fields.push_back({field,0,arr});root->next=stride*count+32;
    }
    Fixture() {
        current=this;
        api.header={sizeof api,1};
        api.type_by_name=[](KilnStr n)->const KilnType* {auto i=current->types.find(std::string(n.ptr,n.len));return i==current->types.end()?nullptr:reinterpret_cast<KilnType*>(i->second.get());};
        api.type_info=[](const KilnType* p,KilnTypeInfo* out)->KilnResult {
            if(!p)return KILN_ERR_NOT_FOUND;
            auto& t=*reinterpret_cast<const Type*>(p);const auto size=out->size;*out={};out->size=size;
            out->type_size=t.bytes;out->kind=static_cast<uint8_t>(t.kind);out->inner=reinterpret_cast<const KilnType*>(t.inner);
            out->field_count=t.kind==KILN_TYPE_ENUM?t.values.size():t.kind==KILN_TYPE_STATIC_ARRAY?t.count:t.fields.size();return KILN_OK;
        };
        api.type_field=[](const KilnType* p,uint32_t i,KilnTypeField* out)->KilnResult {auto& t=*reinterpret_cast<const Type*>(p);if(i>=t.fields.size())return KILN_ERR_NOT_FOUND;auto& f=t.fields[i];*out={{f.name.data(),f.name.size()},reinterpret_cast<KilnType*>(f.type),f.offset};return KILN_OK;};
        api.type_enum=[](const KilnType* p,uint32_t i,KilnStr* name,int64_t* value)->KilnResult {auto& t=*reinterpret_cast<const Type*>(p);if(i>=t.values.size())return KILN_ERR_NOT_FOUND;*name={t.values[i].first.data(),t.values[i].first.size()};*value=t.values[i].second;return KILN_OK;};
        world.header={sizeof world,KILN_WORLD_VERSION};
        world.component_hash=[](KilnStr name){return current->hash(std::string(name.ptr,name.len));};
        world.component=[](KilnEntity e,uint32_t h,uint32_t* n)->const void* {auto i=current->records.find({e,current->components[h],false});if(i==current->records.end())return nullptr;*n=i->second.size();return i->second.data();};
        world.template_component=[](KilnEntity e,uint32_t h,uint32_t* n)->const void* {auto i=current->records.find({e,current->components[h],true});if(i==current->records.end())return nullptr;*n=i->second.size();return i->second.data();};
        world.position=[](KilnEntity,KilnVec3* p)->KilnResult{*p={0,0,0};return KILN_OK;};
        world.entity_open=[](KilnOwner,uint64_t,uint32_t,uint64_t,KilnEntity e,KilnObjectRef* out)->KilnResult {out->entity=e;out->generation=current->generations[e];out->session=1;return KILN_OK;};
        world.entity_validate=[](KilnOwner,const KilnObjectRef* r,KilnObjectInfo* out)->KilnResult {out->status=r->generation==current->generations[r->entity]?KILN_ECS_OK:KILN_ECS_STALE;out->flags=out->status==KILN_ECS_OK?KILN_OBJECT_ALIVE:0;return KILN_OK;};
        gate.header={sizeof gate,1};
        gate.write=[](KilnOwner owner,const KilnGateWrite* w,uint64_t* ticket)->KilnResult {
            if(current->fail_write==static_cast<int>(current->writes.size()))return KILN_ERR_UNAVAILABLE;
            unsigned long long address=0;unsigned bytes=0;const std::string ref(w->ref.ptr,w->ref.len);
            if(std::sscanf(ref.c_str(),"raw[addr:0x%llx:%u]",&address,&bytes)!=2 || bytes>8 || !(w->flags&KILN_GATE_NOW))return KILN_ERR_INVALID_ARGUMENT;
            current->writes.emplace_back(owner,address,bytes,w->value.i);std::memcpy(reinterpret_cast<void*>(address),&w->value.i,bytes);*ticket=current->writes.size();return KILN_OK;
        };
        gate.result=[](uint64_t,KilnGateResult* out)->KilnResult{out->outcome=KILN_GATE_APPLIED;return KILN_OK;};
    }
    const void* service(KilnStr name) {
        const std::string n(name.ptr,name.len);
        if(n==KILN_WORLD_SERVICE)return &world;
        if(n==KILN_TYPES_SERVICE)return &api;
        if(n==KILN_GATE_SERVICE)return &gate;
        return nullptr;
    }
};
} // namespace motion_fixture
