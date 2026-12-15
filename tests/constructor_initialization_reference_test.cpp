#include "../compiler/ConstructorInitialization.hpp"
#include <cstdlib>
#include <iostream>
using namespace oresforge::constructor_init;
static void require(bool ok) { if (!ok) std::abort(); }
int main() {
    std::uint64_t states=0, queries=0, sequences=0, equal=0, bad_read=0, bad_write=0, bad_transfer=0;
    for (Mask entry=0;entry<16;++entry) for (Mask a=0;a<16;++a)
    for (Mask b=0;b<16;++b) for (Mask c=0;c<16;++c) {
        const std::array<Mask,3> paths{a,b,c};
        bool reachable=true;
        for (Mask p:paths) for(unsigned field=0;field<4;++field) {
            const Mask bit=Mask{1}<<field;
            if ((entry&bit)!=0 && (p&bit)==0) reachable=false;
        }
        Facts summary{99,99};
        require(join(4,entry,paths,summary)==reachable);
        if (!reachable) { require(summary.must==99 && summary.may==99); continue; }
        ++states;
        require(equal_join(summary,15)==(a==b && b==c));
        if (equal_join(summary,15)) ++equal;
        for(Mask q=0;q<16;++q) {
            ++queries;
            bool r=true,w=true;
            for(Mask p:paths) for(unsigned field=0;field<4;++field) {
                const Mask bit=Mask{1}<<field;
                if ((q&bit)==0) continue;
                if ((p&bit)==0) r=false;
                if ((p&bit)!=0) w=false;
            }
            require(read(summary,15,q)==r);
            Facts next{99,99};
            require(fresh_write(summary,15,q,next)==w);
            if ((summary.may&q)==q && !r) ++bad_read;
            if ((summary.must&q)==0 && !w) ++bad_write;
            if (!w) { require(next.must==99 && next.may==99); continue; }
            for(Mask q2=0;q2<16;++q2) {
                ++sequences; bool r2=true,w2=true;
                for(Mask p:paths) for(unsigned field=0;field<4;++field) {
                    const Mask bit=Mask{1}<<field;
                    if ((q2&bit)==0) continue;
                    const bool initialized=(p&bit)!=0 || (q&bit)!=0;
                    if (!initialized) r2=false;
                    if (initialized) w2=false;
                }
                require(read(next,15,q2)==r2);
                Facts after{99,99};
                require(fresh_write(next,15,q2,after)==w2);
                if (!w2) require(after.must==99 && after.may==99);
                if ((summary.may&q2)==0 && !w2) ++bad_transfer;
            }
        }
    }
    require(states==6561 && queries==104976 && sequences==160000 && equal==81);
    require(bad_read==68880 && bad_write==55536 && bad_transfer==6095);
    Facts x{7,9}; const Mask high=Mask{1}<<63;
    require(!join(0,0,{0,0,0},x) && x.must==7 && x.may==9);
    require(!join(65,0,{0,0,0},x) && x.must==7 && x.may==9);
    require(!join(63,0,{high,high,high},x) && x.must==7 && x.may==9);
    require(join(64,high,{high,high,high},x) && x.must==high && x.may==high);
    require(read(x,~Mask{0},high));
    require(!fresh_write(x,~Mask{0},high,x) && x.must==high && x.may==high);
    require(!fresh_write(Facts{2,1},15,4,x) && x.must==high && x.may==high);
    require(!read(Facts{2,1},15,0));
    require(fresh_write(x,~Mask{0},1,x) && x.must==(high|1) && x.may==(high|1));
    // Independent concrete oracle for merging already-abstracted CFG states.
    // Each bit is absent, maybe, or definite, giving 3^4 valid facts.
    std::uint64_t merges=0, publications=0, incomplete_equal=0;
    for (Mask am=0;am<16;++am) for (Mask ap=0;ap<16;++ap) {
        if ((am&~ap)!=0) continue;
        const Facts a{am,ap};
        for (Mask bm=0;bm<16;++bm) for (Mask bp=0;bp<16;++bp) {
            if ((bm&~bp)!=0) continue;
            const Facts b{bm,bp};
            Facts joined{99,99};
            require(merge(a,b,15,joined));
            Mask expected_must=15, expected_may=0;
            bool all_complete=true;
            for (Mask concrete=0;concrete<16;++concrete) {
                const bool in_a=(concrete&am)==am && (concrete&~ap)==0;
                const bool in_b=(concrete&bm)==bm && (concrete&~bp)==0;
                if (!in_a && !in_b) continue;
                expected_must&=concrete; expected_may|=concrete;
                all_complete &= concrete==15;
            }
            require(joined.must==expected_must && joined.may==expected_may);
            require(complete(joined,15)==all_complete);
            ++merges; ++publications;
            if (equal_join(joined,15) && !all_complete) ++incomplete_equal;
        }
    }
    require(merges==6561 && publications==6561 && incomplete_equal==15);
    Facts unchanged{7,9};
    require(!merge(Facts{2,1},Facts{0,0},15,unchanged));
    require(unchanged.must==7 && unchanged.may==9);
    require(!complete(Facts{16,16},15));
    require(!complete(Facts{0,0},15));
    require(complete(Facts{~Mask{0},~Mask{0}},~Mask{0}));
    // Exhaustively check the in-place tracker used by the placement parser.
    std::uint64_t order_cases=0, accepted_orders=0;
    for (unsigned length=0, limit=1;length<=5;++length,limit*=5) {
        for (unsigned encoded=0;encoded<limit;++encoded) {
            unsigned digits=encoded;
            std::array<unsigned,5> occurrences{};
            Facts actual{0,0};
            bool accepted=true;
            for(unsigned i=0;i<length;++i) {
                const unsigned slot=digits%5; digits/=5;
                ++occurrences[slot];
                if(accepted) {
                    const Facts before=actual;
                    accepted=fresh_write(actual,15,Mask{1}<<slot,actual);
                    if(!accepted) require(actual.must==before.must && actual.may==before.may);
                }
            }
            const bool expected=occurrences==std::array<unsigned,5>{1,1,1,1,0};
            require((accepted && complete(actual,15))==expected);
            ++order_cases;
            if(expected) ++accepted_orders;
        }
    }
    require(order_cases==3906 && accepted_orders==24);
    std::cout<<"FORGE_PLACEMENT_FIELD_ORDER cases="<<order_cases<<" accepted="<<accepted_orders<<"\n";
    std::cout<<"FORGE_CONSTRUCTOR_ABSTRACT_MERGE merges="<<merges
             <<" publications="<<publications<<" equal_but_incomplete="<<incomplete_equal<<"\n";
    std::cout<<"FORGE_CONSTRUCTOR_INIT_REFERENCE states="<<states<<" queries="<<queries
             <<" sequences="<<sequences<<" equal="<<equal<<" controls="<<bad_read<<","<<bad_write<<","<<bad_transfer<<"\n";
}
