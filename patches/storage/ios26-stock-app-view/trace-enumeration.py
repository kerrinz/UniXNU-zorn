#!/usr/bin/env python3
"""Insert passive observations in the actual XNU directory enumeration source."""


def replace_once(body, old, new):
    if body.count(old) != 1:
        raise ValueError('Directory observation source anchor changed: ' + old[:100])
    return body.replace(old, new)


def attrlist(body, include):
    body = replace_once(body, 'static int\nreaddirattr(',
                        f'#include "{include}"\n\nstatic int\nreaddirattr(')
    start = body.index('static int\nreaddirattr(')
    end = body.index('\n/* common attributes', start)
    prefix, part, suffix = body[:start], body[start:end], body[end:]
    part = replace_once(part, '\t\tif (error) {\n\t\t\tdirentry_done(fvd);',
                        '\t\tif (error) {\n'
                        '\t\t\tzorn26_app_enumeration(dvp, 1, error, 0, al.commonattr, NULL);\n'
                        '\t\t\tdirentry_done(fvd);')
    # The request copy is assigned only after namei succeeds.
    part = part.replace('1, error, 0, al.commonattr, NULL',
                        '1, error, 0, alp->commonattr, (const char *)name_buffer')
    part = replace_once(part, '\t\tif (error) {\n\t\t\tget_error_attributes(',
                        '\t\tif (error) {\n'
                        '\t\t\tzorn26_app_enumeration(dvp, 2, error, 0, alp->commonattr, (const char *)name_buffer);\n'
                        '\t\t\tget_error_attributes(')
    body = prefix + part + suffix
    start = body.index('\ngetattrlistbulk(proc_t')
    end = body.index('\nstatic int\nattrlist_unpack_fixed', start)
    prefix, part, suffix = body[:start], body[start:end], body[end:]
    part = replace_once(part, '\tstruct attrlist al;', '\tstruct attrlist al = {0};')
    part = replace_once(part, 'out:\n\tif (dvp) {\n\t\tvnode_put(dvp);',
                        'out:\n\tif (dvp) {\n'
                        '\t\tzorn26_app_enumeration(dvp, 0, error, (unsigned)*retval, al.commonattr, NULL);\n'
                        '\t\tvnode_put(dvp);')
    return prefix + part + suffix


def syscalls(body):
    hook = 'static int\ngetdirentries_common('
    body = replace_once(body, hook,
        'extern void zorn26_app_enumeration(vnode_t, unsigned, int, unsigned, unsigned, const char *);\n\n' + hook)
    start = body.index(hook)
    end = body.index('\nint\ngetdirentries(', start)
    prefix, part, suffix = body[:start], body[start:end], body[end:]
    # Observe each upper/lower backend before its vnode reference is dropped.
    # units is transferred bytes here; bulk-return units are entry counts.
    old = '\tif (error) {\n\t\t(void)vnode_put(vp);\n\t\tgoto out;\n\t}\n\n#if CONFIG_UNION_MOUNTS'
    part = replace_once(part, old,
        '\tzorn26_app_enumeration(vp, 3, error,\n'
        '\t    (unsigned)(bufsize - uio_resid(auio)), (unsigned)flags, NULL);\n' + old)
    return prefix + part + suffix


def owner(body):
    hook = 'static unsigned retainedCatalogueStage;'
    body = replace_once(body, hook,
        'extern "C" unsigned zorn26_app_enumeration_sample(unsigned, unsigned *);\n' + hook)
    hook = '    used += unsigned(appBytes);'
    return replace_once(body, hook, hook + '''
    // Rotate four buckets per transfer, leaving room for cadence samples.
    for (unsigned at = 0; at < 4; ++at) {
        const unsigned slot = ((completed % 4) * 4) + at;
        unsigned words[9];
        if (!zorn26_app_enumeration_sample(slot, words)) continue;
        const int count = snprintf(line + used, cap - used,
            "K80 ENUM %u %u %u/%u/%u/%u/%u/%08x/%x/%x/%u\\r\\n",
            completed, slot, words[0], words[1], words[2], words[3],
            words[4], words[5], words[6], words[7], words[8]);
        if (count <= 0 || unsigned(count) >= cap - used) return 0;
        used += unsigned(count);
    }''')
