#!/usr/bin/env python3
"""Rebuild and sign the actual freestanding K80 PID 1 with persistent Data mounting."""
import argparse
import json
from pathlib import Path
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
MOD = runpy.run_path(str(HERE / 'build-writable.py'))
replace = MOD['checked_replace']
pin = MOD['BUILD']['file_pin']


def modify(source, isolated_migration=False, stock_persona_init=False, persona_volume_dir=False,
           retained_apfs=False):
    admitted_mode = 4 if retained_apfs else 3 if isolated_migration else 2
    mode_check = f'data_mode != {admitted_mode}' if retained_apfs else f'data_mode < 0 || data_mode > {admitted_mode}'
    mount_name = 'APFS' if retained_apfs else 'HFSX'
    for old, new in (
        ('static int\nmount_writable(void)', '#include "ZornPersistentDataInit26.inc"\n\nstatic int\nmount_writable(void)'),
        ('\tstruct stat st;\n\n\tprintf("\\n-- writable filesystem --\\n");',
         '\tstruct stat st;\n\tint data_mode;\n'
         '\tsize_t data_mode_size = sizeof(data_mode);\n'
         '\tif (sysctlbyname("kern.zorn26_data_mode", &data_mode, &data_mode_size, NULL, 0) != 0 ||\n'
         f'\t    data_mode_size != sizeof(data_mode) || {mode_check}) {{\n'
         '\t\tcheck(0, "validate kernel Data selection");\n\t\treturn 0;\n\t}\n'
         f'\tconst int persistent = data_mode == {admitted_mode};\n'
         '\n\tprintf("\\n-- writable filesystem --\\n");'),
        ('\tok = mount("ramfs", "/private/var", 0, NULL) == 0;',
         '\tok = persistent ? mount_persistent_data() : mount("ramfs", "/private/var", 0, NULL) == 0;'),
        ('\tcheck(ok, "mount a memory filesystem on /private/var");',
         f'\tcheck(ok, persistent ? "mount writable persistent {mount_name} on /private/var" :\n'
         '\t    "mount a memory filesystem on /private/var");'),
        ('    if (!read_required_var_template', '''    if (persistent) {
        const int status = persistent_template_status();
        if (status < 0) {
            check(0, "validate persistent Data template stamp");
            return 0;
        }
        if (status > 0) {
            printf("K80 persistent Data: existing template preserved\\n");
            goto configure_clock;
        }
    }
    if (!read_required_var_template'''),
        ('(mkdir(f[4], mode) == 0 || errno == EEXIST) && chmod(f[4], mode) == 0 &&',
         '(mkdir(f[4], mode) == 0 || (errno == EEXIST &&\n'
         '\t\t\t    (!persistent || (lstat(f[4], &st) == 0 && (st.st_mode & S_IFMT) == S_IFDIR))))\n'
         '\t\t\t    && chmod(f[4], mode) == 0 &&'),
        ('copy_file(const char *from, const char *to, int mode, int uid, int gid)',
         'copy_file(const char *from, const char *to, int mode, int uid, int gid, int durable)'),
        ('\t\tclose(out);\n\t\tok = ok && n == 0 && chmod(to, mode) == 0 && chown(to, uid, gid) == 0;',
         '\t\tok = ok && n == 0 && chmod(to, mode) == 0 && chown(to, uid, gid) == 0;\n'
         '\t\tif (durable)\n\t\t\tok = ok && fsync(out) == 0;\n\t\tclose(out);'),
        ('copy_file(f, t, st.st_mode & 07777, 0, 0)', 'copy_file(f, t, st.st_mode & 07777, 0, 0, 0)'),
        ('(int)parse_number(f[3], 10))) {', '(int)parse_number(f[3], 10), persistent)) {'),
        ('ok = symlink(f[1], f[2]) == 0;',
         'ok = symlink(f[1], f[2]) == 0 ||\n'
         '\t\t\t    (persistent && errno == EEXIST && existing_template_symlink(f[1], f[2]));'),
        ('\tif (ok) {\n\t\tvar_pack();\n\t}', '''\tif (persistent) {
		ok = commit_persistent_template();
		check(ok, "commit persistent Data template stamp");
		if (!ok)
			return 0;
		goto configure_clock;
	}
	var_pack();'''),
        ('\t/*\n\t * the wall clock:', 'configure_clock:\n\t/*\n\t * the wall clock:'),
        ('\tjb = stat("/jb"', '\tif (persistent)\n\t\treturn 1;\n\n\tjb = stat("/jb"'),
        ('mandatory RAMFS Data preparation failed', 'mandatory Data preparation failed'),
        ('    // Fresh volatile Data only for this candidate. Do not restore another\n'
         '    // board/store or write the retained iPadOS17 Data via reference helpers.',
         '    // The selected Data filesystem was prepared before entering launchd.'),
    ):
        source = replace(source, old, new)
    if retained_apfs:
        source = replace(source, 'if (status < 0) {', 'if (status != 1) {')
        source = '#define ZORN_RETAINED_APFS_DATA 1\n' + source
    if stock_persona_init:
        mode_define = '#define ZORN_STOCK_PERSONA_DATA_MODE 3\n' if isolated_migration else ''
        source = replace(source, 'static int\nmount_writable(void)', mode_define +
                         '#include "ZornStockPersonaInit26.inc"\n\nstatic int\nmount_writable(void)')
        source = replace(source, '\trun_rc(in_image("/etc/rc"));',
                         '\tif (!init_stock_persona())\n\t\tpreserve_failed_boot();\n'
                         '\trun_rc(in_image("/etc/rc"));')
    if persona_volume_dir:
        if not stock_persona_init:
            raise ValueError('PersonaVolumes requires the original user-session boot task')
        source = replace(source, '#include "ZornStockPersonaInit26.inc"',
                         '#include "ZornPersonaVolumeDirectory26.inc"\n#include "ZornStockPersonaInit26.inc"')
        source = replace(source, 'configure_clock:\n', 'configure_clock:\n'
                         '\tif (persistent && !prepare_persona_volume_directory())\n\t\treturn 0;\n')
    return source


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--recipe', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--isolated-migration', action='store_true')
    mode.add_argument('--retained-apfs', action='store_true',
                      help='require the UUID-selected writable APFS volume and its existing template')
    parser.add_argument('--stock-persona-init', action='store_true',
                          help='run the original user-session boot task before launchd')
    parser.add_argument('--persona-volume-dir', action='store_true',
                        help='ensure the original session task has its Data/PersonaVolumes directory')
    args = parser.parse_args()
    if args.persona_volume_dir and not args.stock_persona_init:
        parser.error('--persona-volume-dir requires --stock-persona-init')
    recipe = args.recipe.resolve(strict=True)
    output = args.output.resolve()
    output.mkdir(parents=True)
    command = json.loads(recipe.read_text())
    index, = (index for index, arg in enumerate(command) if arg.endswith('/src/init.c'))
    original = Path(command[index]).resolve(strict=True)
    target = output / 'init.c'
    target.write_text(modify(original.read_text(), args.isolated_migration, args.stock_persona_init,
                             args.persona_volume_dir, args.retained_apfs))
    command[index] = str(target)
    result = output / 'init'
    command[command.index('-o') + 1] = str(result)
    command.extend(['-I', str(HERE)])
    (output / 'compile.json').write_text(json.dumps(command, indent=2) + '\n')
    subprocess.run(command, check=True)
    subprocess.run(['/usr/bin/codesign', '--force', '--sign', '-', result], check=True)
    subprocess.run(['/usr/bin/codesign', '--verify', '--strict', result], check=True)
    if subprocess.check_output(['xcrun', 'nm', '-u', result]).strip():
        raise ValueError('PID 1 has unresolved symbols')
    receipt = dict(init=pin(result), recipe=pin(recipe), original_source=pin(original),
                   candidate_source=pin(target), mount_source=pin(HERE / 'ZornPersistentDataInit26.inc'),
                   isolated_migration=args.isolated_migration)
    if args.stock_persona_init:
        receipt['stock_persona_init'] = pin(HERE / 'ZornStockPersonaInit26.inc')
    if args.retained_apfs:
        receipt['retained_apfs'] = True
    if args.persona_volume_dir:
        receipt['persona_volume_dir'] = pin(HERE / 'ZornPersonaVolumeDirectory26.inc')
    (output / 'offline.json').write_text(json.dumps(receipt, indent=2) + '\n')


if __name__ == '__main__':
    main()
