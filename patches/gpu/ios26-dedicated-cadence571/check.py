"""Exercise the compiled candidate packet function at the bounded boot limit."""
from pathlib import Path
import json
import subprocess
import sys
import tempfile

source = Path(sys.argv[1]).resolve()
header = source / "ZornPostAutoRefresh479.h"
if not header.is_file():
    # The incremental native build uses the archived ABI header via its recipe.
    # Do not fall back to the older public compatibility header.
    recipe = json.loads((source.parent / "1230-ZornUfsOwner26.cpo.command.json").read_text())
    arguments = recipe['arguments']
    quoted, included = [], []
    for i, arg in enumerate(arguments):
        if arg in ('-iquote', '-I'):
            (quoted if arg == '-iquote' else included).append(arguments[i + 1])
        elif arg.startswith('-I'):
            included.append(arg[2:])
    for directory in quoted + included:
        candidate = Path(directory)
        if not candidate.is_absolute():
            candidate = Path(recipe['cwd']) / candidate
        if (candidate / header.name).is_file():
            header = candidate / header.name
            break
    if not header.is_file():
        raise SystemExit('Exact native cadence header missing from recorded include paths')
text = (source / "ZornUfsOwner26.cpp").read_text()
packet = text[text.index("static unsigned cadencePacket571"):text.index("static unsigned zorn_gpu_serial_next265")]
pre = """
#include <cassert>
#include <cstdio>
#include <cstring>
#include "ZornPostAutoRefresh479.h"
#define ZORN_CDC_PENDING270 UINT32_MAX
namespace S = ZornPostAutoRefresh479;
static unsigned published;
static bool ended;
static unsigned long long zornTsensLatest441;
static unsigned zornTsensTimeUS441() { return 295000000; }
static bool zorn26_post_refresh_snapshot479(uint32_t (&)[S::Words]) { return ended; }
static bool zorn26_cadence_sample570(unsigned i, uint32_t (&x)[S::Words]) {
    if (i>=published) return false;
    x[S::Config]=ended && i+1==published ? S::Inherited : 0x80000002;
    x[S::BeginUs]=i*1000000; x[S::EndUs]=(i+1)*1000000;
    x[S::InterfaceFrames]=60; x[S::MdpFrames]=61; x[S::CopiedAfter]=i;
    return true;
}
"""
test = """
int main(){
    unsigned frames=16, seen=0;
    char out[3072];
    for (published=0;published<=300;++published) {
        ended=published==300;
        unsigned bytes=cadencePacket571(out,sizeof(out),frames);
        if (bytes==UINT32_MAX) continue;
        assert(bytes && bytes<sizeof(out) && ++frames<=38);
        for(char *p=out;(p=strstr(p,"K80 CADS571 "));++p) {
            unsigned seq,cfg,b,e,s,m,c;
            assert(sscanf(p,"K80 CADS571 %u %x %u %u %u %u %u",&seq,&cfg,&b,&e,&s,&m,&c)==7);
            assert(seq==seen++ && cfg==(seq==299?S::Inherited:0x80000002));
            assert(b==seq*1000000 && e-b==1000000 && s==60 && m==61 && c==seq);
        }
    }
    assert(seen==300 && frames<=38);
}
"""
if "K80 SAOPEN " in packet:
    pre += """
static unsigned zorn26_stock_app_opens() { return published < 300 ? 0xc3 : 0xcf; }
"""
    test = test.replace(
        "        assert(bytes && bytes<sizeof(out) && ++frames<=38);",
        """        assert(bytes && bytes<sizeof(out) && ++frames<=38);
        unsigned transfer, appMask;
        const char *appLine = strstr(out, "K80 SAOPEN ");
        assert(appLine && sscanf(appLine, "K80 SAOPEN %u %x", &transfer, &appMask) == 2);
        assert(transfer == frames - 1 && appMask == (ended ? 0xcf : 0xc3));""",
    )
if "K80 SAPER " in packet:
    pre += """
static unsigned zorn26_stock_persona_outcomes() { return published < 300 ? 0x400 : 0x401; }
"""
    test = test.replace(
        "        for(char *p=out;",
        """        unsigned personaTransfer, personaMask;
        const char *personaLine = strstr(out, "K80 SAPER ");
        assert(personaLine && sscanf(personaLine, "K80 SAPER %u %x", &personaTransfer, &personaMask) == 2);
        assert(personaTransfer == frames - 1 && personaMask == (ended ? 0x401 : 0x400));
        for(char *p=out;""",
    )
if "K80 SAKS " in packet:
    pre += """
static unsigned zorn26_stock_keystore_state() { return published < 300 ? 0x09 : 0x19; }
"""
    test = test.replace(
        "        for(char *p=out;",
        """        unsigned aksTransfer, aksMask;
        const char *aksLine = strstr(out, "K80 SAKS ");
        assert(aksLine && sscanf(aksLine, "K80 SAKS %u %x", &aksTransfer, &aksMask) == 2);
        assert(aksTransfer == frames - 1 && aksMask == (ended ? 0x19 : 0x09));
        for(char *p=out;""",
    )
if "zorn26_stock_session_fs_line(" in packet:
    trace = Path(__file__).resolve().parents[2] / "storage/ios26-unixnu-ramblock/ZornStockSessionStatfs26.inc"
    pre += f"""
struct statfs64 {{ char f_fstypename[16], f_mntonname[1024]; unsigned f_flags; }};
static const char *actor = "unrelated";
static void proc_selfname(char *name, size_t size) {{ snprintf(name, size, "%s", actor); }}
static int copyinstr(uintptr_t address, char *name, size_t size, size_t *copied) {{
    *copied = 0;
    const auto path = reinterpret_cast<const char *>(address);
    if (!path || strlen(path) >= size) return 14;
    *copied = strlen(path) + 1;
    memcpy(name, path, *copied);
    return 0;
}}
#define user_addr_t uintptr_t
#define vm_size_t size_t
#include "{trace}"
#undef vm_size_t
#undef user_addr_t
"""
    test = test.replace("    unsigned frames=16, seen=0;", """
    assert(!strcmp(zorn_session_fs_path(""), "empty-path"));
    assert(!strcmp(zorn_session_fs_path("/private/var/PersonaVolumes"), "/private/var/PersonaVolumes"));
    assert(!strcmp(zorn_session_fs_path("/var/PersonaVolumes/session"), "persona-volume-child"));
    assert(!strcmp(zorn_session_fs_path("/var/PersonaVolumesX/session"), "other"));
    char result[128];
    const struct statfs64 stats = {"hfs", "/private/var", 0x80};
    const auto mobile = reinterpret_cast<uintptr_t>("/var/mobile");
    zorn_stock_session_fs_observe(ZORN_SFS_PATH64, ZORN_SFS_COPYOUT, 0, mobile, &stats);
    assert(zorn26_stock_session_fs_line(16,0,result,sizeof(result)) && strstr(result, " 0 empty"));
    actor = "usermanagerd";
    for (unsigned i=0;i<8;++i)
        zorn_stock_session_fs_observe(ZORN_SFS_PATH64, ZORN_SFS_COPYOUT, 0, mobile, &stats);
    assert(zornSessionFsReserved[0] == 1);
    assert(zorn26_stock_session_fs_line(16,0,result,sizeof(result))
        && strstr(result, "statfs64 copyout 0 /var/mobile hfs /private/var 00000080"));
    zorn_stock_session_fs_observe(ZORN_SFS_PATH64, ZORN_SFS_LOOKUP, 2,
        reinterpret_cast<uintptr_t>("/user-specific"), nullptr);
    assert(zorn26_stock_session_fs_line(17,0,result,sizeof(result)) && strstr(result, "lookup 2 other"));
    zorn_stock_session_fs_observe(ZORN_SFS_PATH64, ZORN_SFS_LOOKUP, 14, 0, nullptr);
    assert(zorn26_stock_session_fs_line(17,1,result,sizeof(result)) && strstr(result, "lookup 14 unavailable"));
    zorn_stock_session_fs_observe(ZORN_SFS_PATH64, ZORN_SFS_LOOKUP, 2,
        reinterpret_cast<uintptr_t>(""), nullptr);
    assert(zorn26_stock_session_fs_line(17,2,result,sizeof(result)) && strstr(result, "lookup 2 empty-path"));
    zorn_stock_session_fs_observe(ZORN_SFS_FD64, ZORN_SFS_POLICY, 1, 0, nullptr);
    assert(zorn26_stock_session_fs_line(19,0,result,sizeof(result)) && strstr(result, "fstatfs64 policy 1 fd"));
    assert(!zorn26_stock_session_fs_line(19,0,result,8));
    for (unsigned i=0;i<8;++i)
        zorn_stock_session_fs_observe(ZORN_SFS_FD64, ZORN_SFS_UPDATE, 10+i, 0, nullptr);
    assert(zornSessionFsReserved[3] == 4);
    char fields[512];
    assert(zorn26_stock_session_fs_fields(fields,sizeof(fields)) == strlen(fields));
    assert(strstr(fields, ",sfs260=0|statfs64|copyout|0|/var/mobile|hfs|/private/var|00000080"));
    assert(strstr(fields, ",sfs261=4|statfs64|lookup|2|other|none|none|00000000"));
    assert(strstr(fields, ",sfs262=8|empty"));
    assert(strstr(fields, ",sfs263=12|fstatfs64|policy|1|fd|none|none|00000000"));
    assert(!zorn26_stock_session_fs_fields(fields,5) && fields[0]==0);
    unsigned frames=16, seen=0;""")
    test = test.replace('        for(char *p=out;', """
        unsigned fsLines=0;
        for (const char *p=out; (p=strstr(p,"K80 SFS26 ")); ++p) {
            unsigned transfer, slot;
            assert(sscanf(p,"K80 SFS26 %u %u",&transfer,&slot)==2);
            assert(transfer==frames-1 && slot==(transfer*4+fsLines)%16);
            ++fsLines;
        }
        assert(fsLines==4);
        for(char *p=out;""")
if "K80 SABOOT " in packet:
    bootstrap = Path(__file__).resolve().parents[2] / "storage/ios26-unixnu-ramblock/ZornStockPersonaBootstrap26.inc"
    pre += f'\nenum {{ PERSONA_TYPE_MAX = 8 }};\n#include "{bootstrap}"\n'
    test = test.replace("    char result[128];", """
    assert(zorn26_stock_persona_boot_field(0) == 0);
    zorn_stock_persona_allocated(4, true);
    assert(zorn26_stock_persona_boot_field(1) == 0);
    actor = "usermanagerd";
    zorn_stock_persona_allocated(0, true);
    zorn_stock_persona_allocated(9, false);
    zorn_stock_persona_allocated(4, false);
    zorn_stock_persona_allocated(5, true);
    zorn_stock_persona_allocated(5, true);
    assert(zorn26_stock_persona_boot_field(1) == 0x30 && zorn26_stock_persona_boot_field(2) == 0x20);
    zorn26_stock_persona_reaped(0);
    zorn26_stock_persona_reaped(9);
    assert(zorn26_stock_persona_boot_field(0) == 0x10000);
    actor = "unrelated";
    char result[128];""")
    test = test.replace("        for(char *p=out;", """
        const char *bootLine = strstr(out, "K80 SABOOT ");
        unsigned seqBoot, waited, types, paths;
        assert(bootLine && sscanf(bootLine,"K80 SABOOT %u %x %x %x",&seqBoot,&waited,&types,&paths)==4);
        assert(seqBoot==frames-1 && waited==0x10000 && types==0x30 && paths==0x20);
        for(char *p=out;""")
if "initializerPart < 2" in text:
    test = test.replace("unsigned frames=16, seen=0;", "unsigned frames=18, seen=0;")
elif "initializerSent" in text:
    test = test.replace("unsigned frames=16, seen=0;", "unsigned frames=17, seen=0;")
with tempfile.TemporaryDirectory() as tmp:
    file = Path(tmp) / "packet.cpp"
    file.write_text(pre + packet + test)
    binary = file.with_suffix("")
    subprocess.run(["clang++","-std=c++17","-fsanitize=address,undefined","-I",str(source),
                    "-I",str(header.parent),str(file),"-o",str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
