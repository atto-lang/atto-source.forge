#include "frame.hpp"
#include <bit>
#include <cstring>
#include <limits>

namespace oresforge::dense {
static_assert(std::endian::native==std::endian::little && sizeof(void*)==8);
static_assert(std::numeric_limits<double>::is_iec559 && sizeof(double)==8);
using I = std::int64_t;

int run(Entry entry, std::uint8_t* memory, I budget, I* result) noexcept {
    if (!entry || !memory || !result || budget<0 || budget>1048576) return 3;
    std::memset(memory,0,static_cast<std::size_t>(budget));
    Frame f{0,memory,0,budget};
    const I answer=entry(&f);
    if (f.status==0) *result=answer;
    return f.status;
}

// All guest references are signed byte offsets. Check first, then form a
// pointer. Use memcpy for the disjoint eight-byte slots even on an unaligned
// caller buffer. Forge storage has the same length/capacity/data header as
// the frontend's typed array lowering.
extern "C" I forge_reserve(Frame* f,I size) noexcept {
    if (size<0 || size>f->limit-f->used) { f->status=3; return 0; }
    const I start=f->used;
    f->used+=size;
    return start;
}
extern "C" I forge_get(Frame* f,I address) noexcept {
    if (address<0 || address>f->used-8) { f->status=10; return 0; }
    I value;
    std::memcpy(&value,f->memory+address,sizeof(value));
    return value;
}
extern "C" void forge_put(Frame* f,I address,I value) noexcept {
    if (address<0 || address>f->used-8) { f->status=10; return; }
    std::memcpy(f->memory+address,&value,sizeof(value));
}
static bool valid(Frame* f,I array,I& length,I& capacity,I& data) noexcept {
    if (array<0 || array>f->used-24) return false;
    length=forge_get(f,array);
    capacity=forge_get(f,array+8);
    data=forge_get(f,array+16);
    return length>=0 && capacity>=length && data>=0 && data<=f->used
        && capacity<=(f->used-data)/8;
}
extern "C" I forge_cell(Frame* f,I array,I index) noexcept {
    I length,capacity,data;
    if (!valid(f,array,length,capacity,data) || index<0 || index>=length) {
        f->status=10;
        return 0;
    }
    return data+index*8;
}
extern "C" I forge_storage(Frame* f,I array,I count,int grow) noexcept {
    I length,capacity,data;
    if (!valid(f,array,length,capacity,data) || count<length || count>f->limit/8) {
        f->status=3;
        return 0;
    }
    if (grow && data+capacity*8==f->used) {
        forge_reserve(f,(count-capacity)*8);
        return data;
    }
    const I next=forge_reserve(f,count*8);
    if (!f->status && length!=0) {
        std::memcpy(f->memory+next,f->memory+data,static_cast<std::size_t>(length)*8);
    }
    return next;
}
}
