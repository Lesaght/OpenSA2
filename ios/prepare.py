"""Generate Darwin wrappers for OpenSA2's GNU ld --wrap hooks."""
from pathlib import Path
import re
dest=Path("private/generated")
dest.mkdir(parents=True,exist_ok=True)
rec=Path('host/sa2_present_rec.c').read_text()
(dest/'recorder.c').write_text(rec.replace('__wrap_##','').replace('__wrap_', ''))
for unit,pat in [('function_table_impl','sa2_ft_add'),('sa2_d3d9',r'sa2_d3d9_(?:make_d3d9|d3dx_\w+)')]:
    src=Path('runtime/'+unit+'.c').read_text()
    names=set(re.findall(r'\b('+pat+r')\(',src))
    prefix=''.join('#define '+n+' __real_'+n+'\n' for n in sorted(names) if n in rec)
    (dest/(unit+'.c')).write_text(prefix+src)
# Keep the thread-local trap channel. Bounds and arithmetic checks raise explicit
# traps, leaving Darwin's process-wide crash handlers under system control.
trap=Path('runtime/sa2_trap.c').read_text()
(dest/'trap.c').write_text('#include "sa2_trap.h"\n#include <stdio.h>\n#include <stdarg.h>\n#include <string.h>\n#include <unistd.h>\n'+trap[trap.index('static _Thread_local sigjmp_buf'):trap.index('/* Set while the fault report')] + """
void sa2_trap_install_handlers(void) {}
void sa2_trap_thread_init(void) {}
void sa2_trap_thread_fini(void) {}
""")

ft=dest/'function_table_impl.c'
ft.write_text(ft.read_text().replace('return e ? e->fn : NULL;', '''extern void *ios_entry(void*, uint32_t, void*);
    return e ? e->fn : (va >= 0x401000 && va < 0x872e00 ? ios_entry : NULL);'''))
import ast
cfg=Path('host/install/sa2_config.cpp').read_text()
for name in ['UserConfig','Keyboard']:
    lines=cfg.split('{"Config/'+name+'.cfg",',1)[1].split('}',1)[0]
    (dest/(name+'.cfg')).write_text(ast.literal_eval('('+lines+')'))
# Advertise only the default locale with complete CRT language and country data.
locale=Path('runtime/sa2_locale.c').read_text()
(dest/'sa2_locale.c').write_text(locale.replace('return SA2_NLS_INSTALLED;', 'return 1;').replace('uint32_t sa2_locale_installed_at(uint32_t i) {','uint32_t sa2_locale_installed_at(uint32_t i) { if (!i) return 0x409;'))
rt=Path('runtime/remill_runtime.cpp').read_text()
(dest/'f80.inc').write_text(rt[rt.index('extern "C" uint16_t sa2_rt_cw_from_round'):rt.index('extern "C" int sa2_rt_get_host_round')]+rt[rt.index('/* ------------------------------------------------------------ x87 models'):])
# The game and player live in one process. Pass pipe descriptors directly.
def adapt(src,name,changes):
    data=Path(src).read_text()
    for before,after in changes:
        if before not in data: raise ValueError(before)
        data=data.replace(before,after)
    (dest/name).write_text(data)
adapt(dest/'recorder.c','recorder.c',[
    ('g_fd = open(g_trace_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);',
     'g_fd = getenv("OPENSA2_VIDEO") ? dup(atoi(getenv("OPENSA2_VIDEO"))) : open(g_trace_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);')])
adapt('runtime/sa2_dinput.c','sa2_dinput.c',[
    ('open(g_in.path, O_RDONLY | O_NONBLOCK | O_CLOEXEC)', 'dup(atoi(g_in.path))'),
    ('if (stat(path, &sb)) {','if (fstat(atoi(path), &sb)) {'),
    ('if (sigaction(SIGTERM, &sa, NULL)) {','if (0) {')])
adapt('runtime/sa2_tweaks.c','sa2_tweaks.c',[
    ('__attribute__((constructor)) static void sa2_tweaks_read', 'void sa2_tweaks_read')])
adapt(dest/'recorder.c','recorder.c',[
    ('if (atexit(rec_exit)) {', 'if (!getenv("OPENSA2_VIDEO") && atexit(rec_exit)) {'),
    ('static int wr_flush(void) {','''#ifdef OPENSA2_IOS_CHANNEL
#include "frame_channel.h"
#endif
static int wr_flush(void) {
#ifdef OPENSA2_IOS_CHANNEL
    if (getenv("OPENSA2_VIDEO")) {
        if (!ios_publish_frame(g_fd, &g_buf, &g_cap, g_len)) {
            rec_disable("iOS frame channel closed");
            return 0;
        }
        g_file_bytes += g_len;
        g_len = 0;
        ++g_flushes;
        return 1;
    }
#endif''')])
