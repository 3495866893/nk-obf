# NK QSec / anti-cheat report patch. Runs inside the game's CPython 2.7.
import sys

_NK_LIST = 987654321
_NK_QSEC_CLASS = {
    'CheckDbgState': False,
    'CheckEmulator': False,
    'CheckTraceState': False,
    'InitTaskTrace': None,
    'InitTaskStat': None,
    'InitTaskWchan': None,
    'CheckAndroidHoneyPot': -1,
    'CheckIOSHoneyPot': -1,
    'InitAndroidHoneyPot': None,
    'InitIOSHoneyPot': None,
    'CheckSignComplete': None,
    'CheckAndroidInlineFuncs': None,
    'CheckAndroidInlineOffset': None,
    'InitDynamicMemCheck': None,
    'OnDynamicMemSelfCheck': _NK_LIST,
    'DynamicMemFetch': _NK_LIST,
    'OnQSecCheck': None,
    'CheckEarlyHoneys': None,
    'CheckEngineMem': None,
    'CheckVersion': True,
    'CheckGotTable': None,
    'IsInlineHooked': False,
    'CheckOpcode': 0,
    'GoCheck': None,
    'OnTickCheck': None,
    'PyOnS17Success': None,
    'OnServerCheck': None,
    'InvokeCmd': None,
}
_NK_QSEC_INSTANCE = {
    'CheckDbgState': None,
    'CheckEmulator': None,
    'CheckEarlyHoneys': None,
    'CheckEngineMem': None,
    'CheckGotTable': None,
    'CheckSignComplete': None,
    'OnQSecCheck': None,
    'PyOnS17Success': None,
    'IsInlineHooked': False,
    'CheckAndroidHoneyPot': -1,
    'CheckIOSHoneyPot': -1,
}
_NK_QSEC_SWITCHES = (
    'android_honey_switch',
    'ios_honey_switch',
    'android_trace_id_check_switch',
    'android_emulator_switch',
    'android_sign_check_switch',
    'android_enginemem_check_switch',
    'android_version_check_switch',
    'android_gottable_check_switch',
    'android_stat_stat_switch',
    'android_wchan_switch',
)
_NK_QSEC_SWITCHES_PLURAL = (
    'android_honey_switchs',
    'ios_honey_switchs',
    'android_trace_id_check_switchs',
    'android_emulator_switchs',
    'android_sign_check_switchs',
    'android_enginemem_check_switchs',
    'android_version_check_switchs',
    'android_gottable_check_switchs',
    'android_stat_stat_switchs',
    'android_wchan_switchs',
)
_NK_LOG_METHODS = (
    'log_apk_cheat',
    'log_new_check',
    'check_apk_sign',
    'log_anti_plug_report',
    'log_acsdk_init_finished',
    'log_data_to_sa',
    'log_so_list',
)
_NK_QSEC_STATUS_FILE = '/data/data/com.netease.x19/files/nk_qsec_status.txt'


def _nk_hook(value):
    if value == _NK_LIST:
        def hook(*args, **kwargs):
            return []
        return hook

    def hook(*args, **kwargs):
        return value
    return hook


def _nk_noop(*args, **kwargs):
    return None


def _nk_true(*args, **kwargs):
    return True


def _nk_patch_qsec():
    try:
        qsec = sys.modules.get('QSecImp')
    except Exception:
        qsec = None
    if qsec is None:
        return False, False
    for name, value in _NK_QSEC_CLASS.items():
        try:
            setattr(qsec, name, _nk_hook(value))
        except Exception:
            pass
    mgr = None
    try:
        mgr = qsec.getInstance()
    except Exception:
        mgr = None
    if mgr is not None:
        for name, value in _NK_QSEC_INSTANCE.items():
            try:
                setattr(mgr, name, _nk_hook(value))
            except Exception:
                pass
        for name in _NK_QSEC_SWITCHES:
            try:
                setattr(mgr, name, False)
            except Exception:
                pass
        for name in _NK_QSEC_SWITCHES_PLURAL:
            try:
                setattr(mgr, name, False)
            except Exception:
                pass
    return True, mgr is not None


def _nk_patch_logs():
    try:
        log_mgr = sys.modules.get('log_mgr')
    except Exception:
        log_mgr = None
    if log_mgr is not None:
        try:
            inst = getattr(log_mgr, 'instance', None)
        except Exception:
            inst = None
        if inst is not None:
            try:
                cls = inst.__class__
                for name in _NK_LOG_METHODS:
                    setattr(cls, name, _nk_noop)
                setattr(cls, '_rn_launcher_time', 0)
            except Exception:
                pass
            try:
                setattr(inst, '_rn_launcher_time', 0)
            except Exception:
                pass
    try:
        proxy = sys.modules.get('network_proxy')
    except Exception:
        proxy = None
    if proxy is not None:
        try:
            setattr(proxy, 'cs_check_apk_sign', _nk_noop)
        except Exception:
            pass
    try:
        setting = sys.modules.get('_setting')
    except Exception:
        setting = None
    if setting is not None:
        try:
            setattr(setting, 'is_valid_package_sign', _nk_true)
        except Exception:
            pass


def _nk_disable_sdk():
    try:
        utility = sys.modules.get('utility')
    except Exception:
        utility = None
    if utility is not None:
        for name, value in (
            ('setup_anti_plug_sdk', _nk_noop),
            ('init_anti_plug_sdk', _nk_noop),
            ('is_anti_plug_inited', _nk_true),
        ):
            try:
                setattr(utility, name, value)
            except Exception:
                pass
    try:
        engine = sys.modules.get('engine_notify_handler')
    except Exception:
        engine = None
    if engine is not None:
        try:
            inst = getattr(engine, 'instance', None)
        except Exception:
            inst = None
        if inst is not None:
            try:
                cls = inst.__class__
                setattr(cls, 'acsdk_init_finised', _nk_noop)
                setattr(cls, 'acsdk_init_finished', _nk_noop)
            except Exception:
                pass


_nk_disable_sdk()
_qsec_seen, _qsec_mgr = _nk_patch_qsec()
_nk_patch_logs()
_state = 'qsec=%s mgr=%s utility=%s engine=%s logmgr=%s proxy=%s setting=%s' % (
    _qsec_seen,
    _qsec_mgr,
    'utility' in sys.modules,
    'engine_notify_handler' in sys.modules,
    'log_mgr' in sys.modules,
    'network_proxy' in sys.modules,
    '_setting' in sys.modules,
)
if globals().get('_nk_qsec_state') != _state:
    globals()['_nk_qsec_state'] = _state
    try:
        f = open(_NK_QSEC_STATUS_FILE, 'w')
        try:
            f.write(_state)
        finally:
            f.close()
    except Exception:
        pass
