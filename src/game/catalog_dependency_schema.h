#pragma once
#include "game/catalog_lifetime_ledger.h"
#include <cstring>

// PREPARED ONLY. Pure reads under the caller's CATHODE + ledger read fence.
// Schema derives from original3BCEC0/3A15B0 and their typed constructors;
// unrecognized edges are refused, not treated as integer-looking pointers.
namespace aimp::catalog_lifetime {
struct ClosureResult {
    bool complete=false;unsigned catalogs=0,nodes=0,items=0,strings=0;
    uintptr_t failedAddress=0;uint32_t failedList=0;const char* reason="closure_not_checked";
};
template<class Read> class DependencyWalker {
    Ledger& ledger;Read read;uintptr_t base;ClosureResult result{};
    std::array<uint64_t,MaxCatalogs> stack{},completed{};unsigned depth=0,completedCount=0;
    uint32_t stringBytes=0;
    std::array<bool,MaxAllocations>* visited=nullptr;
    void Visit(const Allocation* a){if(visited&&a)(*visited)[size_t(a-ledger.allocations.data())]=true;}
    bool Deny(const char* reason,uintptr_t at){result.reason=reason;result.failedAddress=at;return false;}
    bool Word(uintptr_t at,uint32_t& out){return read(at,&out,4)||Deny("catalog_dependency_unreadable",at);}
    bool Span(uint64_t token,uintptr_t at,uint32_t bytes){
        const auto* a=ledger.Find(at);
        if(!(a&&a->catalog==token&&a->retained&&a->bytes>=bytes&&ledger.Matches(*a)))return Deny("catalog_dependency_allocation_unproved",at);
        Visit(a);return true;
    }
    bool String(uint64_t token,uintptr_t field){
        uint32_t pointer=0;if(!Word(field,pointer))return false;if(!pointer)return true;
        const auto* a=ledger.Find(pointer);
        if(!a||a->catalog!=token||!a->retained||!ledger.Matches(*a)||!a->bytes||a->bytes>1024*1024)
            return Deny("catalog_owned_string_allocation_unproved",pointer);
        Visit(a);
        // +04 may alias +08. Neither duplicates nor nulls imply a second lease.
        for(uint32_t n=0;n<a->bytes;++n){if(++stringBytes>16*1024*1024)return Deny("catalog_string_read_budget_exceeded",pointer);
            char value=0;if(!read(pointer+n,&value,1))return Deny("catalog_owned_string_unreadable",pointer);
            if(!value){++result.strings;return true;}}
        return Deny("catalog_owned_string_not_terminated",pointer);
    }
    bool Strings(uint64_t token,uintptr_t value,const unsigned* offsets,unsigned count){
        for(unsigned n=0;n<count;++n)if(!String(token,value+offsets[n]))return false;return true;
    }
    bool Member(uint64_t token,uintptr_t catalog,unsigned header,uintptr_t value){
        uint32_t node=0;if(!Word(catalog+header+4,node))return false;
        unsigned seen=0;while(node){if(++seen>4096||!Span(token,node,12))return Deny("catalog_member_list_unproved",node);
            uint32_t item=0,next=0;if(!Word(node,item)||!Word(node+8,next))return false;if(item==value)return true;node=next;}
        return Deny("catalog_dependency_not_in_authored_list",value);
    }
    bool Borrow(uint64_t token,uintptr_t value){
        if(!value)return Deny("catalog_borrow_is_null",value);
        const auto* a=ledger.Find(value);if(!a||!ledger.Matches(*a))return Deny("catalog_borrow_allocation_unproved",value);
        Visit(a);
        if(a->catalog==token)return true;
        bool observed=false;for(unsigned n=0;n<ledger.borrowCount;++n){const auto& b=ledger.borrows[n];
            if(b.catalog==token&&b.allocation.serial==a->serial&&ledger.Matches(b.allocation)){observed=true;break;}}
        if(!observed)return Deny("catalog_borrow_native_lookup_unobserved",value);
        return Catalog(a->catalog);
    }
    bool InlineRecipeList(uint64_t token,uintptr_t header){
        uint32_t vt=0,node=0,tail=0;if(!Word(header,vt)||!Word(header+4,node)||!Word(header+8,tail))return false;
        if(vt!=base+0xEF3EA0)return Deny("catalog_recipe_list_type_changed",header);
        uintptr_t prior=0;unsigned count=0;while(node){
            if(++count>4096||!Span(token,node,0x30))return Deny("catalog_recipe_node_unproved",node);
            uint32_t back=0,next=0;if(!Word(node+0x28,back)||!Word(node+0x2C,next))return false;
            if(back!=prior)return Deny("catalog_recipe_links_changed",node);
            //395100 copies0x28 inline bytes (quantity/name), then links+28/+2C.
            prior=node;node=next;++result.nodes;
        }
        return prior==tail||Deny("catalog_recipe_tail_changed",header);
    }
    bool Item(uint64_t token,uintptr_t catalog,uintptr_t item){
        if(!Span(token,item,0x50))return false;
        uint32_t vt=0,kind=0;if(!Word(item,vt)||!Word(item+0xC,kind))return false;
        uint32_t bytes=0;
        if(vt==base+0xEF3920&&kind==4)bytes=0x50;
        else if(vt==base+0xEF4108&&kind==1)bytes=0x5C;
        else if(vt==base+0xEF40B0&&kind==5)bytes=0x58;
        else if(vt==base+0xEF4050&&kind==7)bytes=0x7C;
        else if(vt==base+0xEF3980&&(kind==3||kind==8))bytes=0x78;
        else return Deny("catalog_item_native_type_uncovered",item);
        if(!Span(token,item,bytes))return false;
        constexpr unsigned common[]={4,8,0x28,0x2C,0x30,0x34,0x44};
        if(!Strings(token,item,common,7))return false;
        uint32_t slot=0;if(!Word(item+0x48,slot))return false;
        if(slot&&(!Span(token,slot,0x18)||!Member(token,catalog,0x4C,slot)))return false;
        if(kind==5){uint32_t target=0;if(!Word(item+0x50,target)||!Borrow(token,target))return false;}
        if(kind==3||kind==7||kind==8){constexpr unsigned owned[]={0x50,0x58};if(!Strings(token,item,owned,2))return false;
            // Exact type layout is known; remaining runtime fields must also
            // be neutralized by the separate native held retirement receipt.
            // They are never interpreted as definition allocation addresses.
        }
        ++result.items;return true;
    }
    bool Value(uint64_t token,uintptr_t catalog,unsigned header,uintptr_t value){
        switch(header){
        case 0:return Item(token,catalog,value);
        case 0xC:return Span(token,value,0xA8)&&InlineRecipeList(token,value)&&InlineRecipeList(token,value+0xC);
        case 0x18:{if(!Span(token,value,0x14))return false;
            for(unsigned n=0;n<3;++n){uint32_t target=0;if(!Word(value+n*4,target)||!Borrow(token,target))return false;}return true;}
        case 0x24:return Deny("catalog_reserved_list_nonempty",value); //Not populated by audited3BCEC0 family.
        case 0x30:return Span(token,value,8)&&String(token,value);
        case 0x3C:return Span(token,value,0x54)&&List(token,catalog,value+0x48,0x1000);
        case 0x4C:return Span(token,value,0x18)&&String(token,value);
        case 0x58:return Span(token,value,8)&&String(token,value+4);
        case 0x64:return Span(token,value,4)&&String(token,value);
        case 0x70:{constexpr unsigned fields[]={4,8,12};return Span(token,value,16)&&Strings(token,value,fields,3);}
        case 0x7C:{constexpr unsigned fields[]={4,8};return Span(token,value,16)&&Strings(token,value,fields,2);}
        case 0x88:{constexpr unsigned fields[]={4,8,12,16,20,24,28};return Span(token,value,0x24)&&Strings(token,value,fields,7);}
        case 0x94:{constexpr unsigned fields[]={4,8,12,16,20,24,28,32};return Span(token,value,0x24)&&Strings(token,value,fields,8);}
        case 0xA0:{constexpr unsigned fields[]={4,8,12,16,20};return Span(token,value,0x18)&&Strings(token,value,fields,5);}
        case 0xAC:return Span(token,value,0x20); //Eight native numeric gameplay settings.
        case 0xB8:return Span(token,value,8); //Tool level + max difficulty.
        case 0xC4:return Span(token,value,4)&&String(token,value);
        case 0x1000:return Span(token,value,0x44); //Playlist clip name is inline64B plus index.
        default:return Deny("catalog_list_schema_uncovered",value);
        }
    }
    bool List(uint64_t token,uintptr_t catalog,uintptr_t header,unsigned schema){
        uint32_t vt=0,node=0,tail=0;if(!Word(header,vt)||!Word(header+4,node)||!Word(header+8,tail))return false;
        if(vt!=base+0xEF3EA4)return Deny("catalog_list_type_changed",header);
        uintptr_t prior=0;unsigned count=0;while(node){
            if(++count>4096||++result.nodes>MaxAllocations||!Span(token,node,12))return Deny("catalog_list_node_unproved",node);
            uint32_t value=0,back=0,next=0;if(!Word(node,value)||!Word(node+4,back)||!Word(node+8,next))return false;
            if(back!=prior||!value)return Deny("catalog_list_link_or_value_changed",node);
            result.failedList=schema;if(!Value(token,catalog,schema,value))return false;prior=node;node=next;
        }
        return prior==tail||Deny("catalog_list_tail_changed",header);
    }
    bool Catalog(uint64_t token){
        auto* c=ledger.FindCatalog(token);if(!c||!ledger.TranscriptCurrent(token))return Deny("catalog_transcript_not_current",c?c->pointer:0);
        if(!c->staticModule&&(!c->root.serial||!ledger.Matches(c->root)))return Deny("catalog_root_allocation_unproved",c->pointer);
        if(c->root.serial)Visit(ledger.Find(c->root.pointer));
        for(unsigned n=0;n<completedCount;++n)if(completed[n]==token)return true;
        if(depth==stack.size())return Deny("catalog_dependency_depth_exceeded",c->pointer);
        for(unsigned n=0;n<depth;++n)if(stack[n]==token)return Deny("catalog_dependency_cycle",c->pointer);
        stack[depth++]=token;++result.catalogs;
        constexpr unsigned headers[]={0,0xC,0x18,0x24,0x30,0x3C,0x4C,0x58,0x64,0x70,0x7C,0x88,0x94,0xA0,0xAC,0xB8,0xC4};
        for(const auto h:headers)if(!List(token,c->pointer,c->pointer+h,h)){--depth;return false;}
        --depth;completed[completedCount++]=token;return true;
    }
public:
    DependencyWalker(Ledger& value,uintptr_t image,Read copy):ledger(value),read(copy),base(image){}
    ClosureResult Check(uint64_t token,std::array<bool,MaxAllocations>* marks=nullptr){visited=marks;
        if(visited)visited->fill(false);result.complete=Catalog(token);if(result.complete){result.reason="native_catalog_dependency_schema_complete";result.failedAddress=0;result.failedList=0;}return result;}
};
}
