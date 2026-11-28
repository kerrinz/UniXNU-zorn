#!/usr/bin/env python3
"""Run the exact XNU personality parser with a small host collection shim."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile


def run(source, table, out):
    text = source.read_text()
    definition = table.read_text().split('static const char kZornRetainedPersonalities[] =\n', 1)[1]
    initializer = definition.split('extern "C"', 1)[0]
    corrected = ''.join(json.loads(value) for value in
                        re.findall(r'^\s+("[^"\n]+")\s*;?$', initializer, re.M))
    mask = "'Content Mask'    = 'GUID_partition_scheme';"
    if corrected.count(mask) != 1:
        raise ValueError('Expected the quoted GUID personality content mask')
    (out / 'before.iokit').write_text(corrected.replace(mask, mask.replace("'GUID_partition_scheme'",
                                                                          'GUID_partition_scheme')))
    (out / 'after.iokit').write_text(corrected)

    shim=r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <unordered_map>
#include <vector>
struct OSObject {
    virtual ~OSObject() = default;
    unsigned refs=1;
    void release() { if (!--refs) delete this; }
    void retain() { ++refs; }
};
struct OSString : OSObject {
    std::string value;
    static OSString *withCString(const char *s) { auto *o=new OSString; o->value=s; return o; }
};
struct OSDictionary : OSObject {
    std::unordered_map<std::string,OSObject *> values;
    static OSDictionary *withCapacity(int) { return new OSDictionary; }
    void setObject(const char *key, OSObject *obj) { obj->retain(); values.emplace(key,obj); }
    void setObject(OSString *key, OSObject *obj) { setObject(key->value.c_str(),obj); }
    OSObject *getObject(const char *key) { auto it=values.find(key); return it==values.end()?nullptr:it->second; }
    ~OSDictionary() override { for(auto &v: values) v.second->release(); }
};
struct OSArray : OSObject {
    std::vector<OSObject *> elements;
    static OSArray *withCapacity(int) { return new OSArray; }
    unsigned getCapacity() { return elements.size(); }
    void setObject(OSObject *obj) { obj->retain(); elements.push_back(obj); }
    ~OSArray() override { for(auto *v: elements) v->release(); }
};
struct OSSet : OSObject { static OSSet *withArray(OSArray *, int) { return new OSSet; } };
struct OSData : OSObject {
    static OSData *withBytes(void *, int) { return new OSData; }
    static OSData *withCapacity(int) { return new OSData; }
};
struct OSNumber : OSObject { static OSNumber *withNumber(unsigned long long, int) { return new OSNumber; } };
struct OSBoolean : OSObject { static OSBoolean *withBoolean(bool) { return new OSBoolean; } };
using lck_mtx_t = int;
using lck_grp_t = int;
lck_grp_t *IOLockGroup;
#define LCK_ATTR_NULL nullptr
static lck_mtx_t *lck_mtx_alloc_init(lck_grp_t *, void *) { static int lock; return &lock; }
static void lck_mtx_lock(lck_mtx_t *) {}
static void lck_mtx_unlock(lck_mtx_t *) {}
'''
    start=text.index('#include <libkern/c++/OSMetaClass.h>')
    end=text.index('\ntypedef struct object',start)
    text=text[:start]+shim+text[end:]
    start=text.index('__BEGIN_DECLS\n#include <kern/kalloc.h>')
    end=text.index('/* Enabling traces. */',start) if '/* Enabling traces. */' in text else text.index('/* Enabling traces.  */',start)
    text=text[:start]+'''
    #define malloc_type(T) static_cast<T*>(calloc(1,sizeof(T)))
    #define free_type(T,addr) free(addr)
    static void safe_free(void *addr, size_t) { free(addr); }
    static void *resize_for_parser(void *addr, size_t, size_t bytes) { return realloc(addr,bytes); }
    #define realloc(addr,old,bytes) resize_for_parser(addr,old,bytes)
    #ifndef __clang_analyzer__
    '''+text[end:]
    text=text.replace('__BEGIN_DECLS\n#include <kern/locks.h>\n__END_DECLS\n','',1)
    text+=r'''
int main(int argc,char **argv)
{
    assert(argc==3);
    for(int i=1;i<argc;++i) {
        std::ifstream input(argv[i]);
        std::string value((std::istreambuf_iterator<char>(input)), {});
        OSString *error = nullptr;
        auto *object = OSUnserialize(value.c_str(),&error);
        if(i==1) {
            assert(!object && error);
            printf("Before: %s",error->value.c_str());
            error->release();
        } else {
            if(error) fprintf(stderr,"%s",error->value.c_str());
            auto *list=dynamic_cast<OSArray *>(object);
            assert(list && !error && list->elements.size()==4);
            auto *record=dynamic_cast<OSDictionary *>(list->elements[2]);
            assert(record && dynamic_cast<OSString *>(record->getObject("Content Mask"))->value=="GUID_partition_scheme");
            list->release();
            puts("After: exact XNU parser accepted all four personalities");
        }
    }
}
'''
    cpp=out/'xnu-parser-host.cpp'
    cpp.write_text(text)
    subprocess.run(['xcrun','clang++','-std=c++17','-w',cpp,'-o',out/'xnu-parser-host'],check=True)
    subprocess.run([out/'xnu-parser-host',out/'before.iokit',out/'after.iokit'],check=True)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--xnu-parser', required=True, type=Path)
    parser.add_argument('--table-source', required=True, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='zorn-iokit-personalities-') as directory:
        run(args.xnu_parser, args.table_source, Path(directory))


if __name__ == '__main__':
    main()
