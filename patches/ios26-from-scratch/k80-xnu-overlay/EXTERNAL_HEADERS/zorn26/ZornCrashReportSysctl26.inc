// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(ARM64_BOARD_CONFIG_ZORN)
static int zorn26_crash_report_sysctl SYSCTL_HANDLER_ARGS {
    int error;
    if(req->newptr) {
        if(!req->p || proc_uniqueid(req->p)!=__atomic_load_n(&zornCrashHelperIdentity26,__ATOMIC_ACQUIRE))return EPERM;
        if(req->newlen!=sizeof(ZornCrashReport26))return EINVAL;
        ZornCrashReport26 submitted;
        error=SYSCTL_IN(req,&submitted,sizeof(submitted));if(error)return error;
        error=zorn26_crash_submit(proc_uniqueid(req->p),&submitted);if(error)return error;
    }
    if(req->oldptr || !req->newptr) {
        ZornCrashReport26 observed;
        error=zorn26_crash_snapshot(&observed);if(error)return error;
        return SYSCTL_OUT(req,&observed,sizeof(observed));
    }
    return 0;
}
SYSCTL_PROC(_kern,OID_AUTO,zorn26_crash_report,CTLTYPE_OPAQUE|CTLFLAG_RW|CTLFLAG_LOCKED,
            0,0,zorn26_crash_report_sysctl,"S,ZornCrashReport26","Bounded ordinary first-SpringBoard crash diagnostic");
#endif
