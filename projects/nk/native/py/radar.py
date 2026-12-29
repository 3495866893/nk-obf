# NK radar data collector. Executed by the native Python bridge inside the game.
try:
    import os
except Exception:
    os = None
try:
    import mod.client.extraClientApi as clientApi
except Exception:
    clientApi = None

_NK_RADAR_FILE = '/data/data/com.netease.x19/files/nk_radar.txt'
_NK_RADAR_TMP = '/data/data/com.netease.x19/files/nk_radar.tmp'
_NK_RADAR_STATUS = '/data/data/com.netease.x19/files/nk_radar_status.txt'
_NK_RADAR_RADIUS = 64


def _nk_radar_status(text):
    try:
        f = open(_NK_RADAR_STATUS, 'w')
        try:
            f.write(str(text))
        finally:
            f.close()
    except Exception:
        pass


def _nk_radar_tick():
    try:
        factory = globals().get('_nk_factory')
        game = globals().get('_nk_game')
        level = globals().get('_nk_level')
        local = globals().get('_nk_local')
        enum = globals().get('_nk_enum')
        if factory is None or game is None or level is None or local is None or enum is None:
            return
        lpos = factory.CreatePos(local).GetPos()
        if not lpos:
            return
        yaw = 0.0
        try:
            rot = factory.CreateCamera(level).GetCameraRotation()
            if rot and len(rot) >= 2:
                yaw = float(rot[1])
        except Exception:
            pass
        lhp = 20.0
        try:
            lhp = float(factory.CreateAttr(local).GetAttrValue(enum.AttrType.HEALTH))
        except Exception:
            pass
        rows = []
        try:
            players = game.GetEntitiesAroundByType(local, _NK_RADAR_RADIUS, enum.EntityType.Player)
        except Exception:
            players = []
        if players:
            for pid in players:
                try:
                    if pid == local:
                        continue
                    p = factory.CreatePos(pid).GetPos()
                    if not p:
                        continue
                    hp = 20.0
                    try:
                        hp = float(factory.CreateAttr(pid).GetAttrValue(enum.AttrType.HEALTH))
                    except Exception:
                        pass
                    rows.append('%.4f %.4f %.4f %.2f' % (
                        float(p[0]), float(p[1]), float(p[2]), hp))
                except Exception:
                    pass
        parts = [
            '%.4f %.4f %.4f %.3f %.2f' % (
                float(lpos[0]), float(lpos[1]), float(lpos[2]), yaw, lhp),
            str(len(rows))
        ]
        parts.extend(rows)
        data = '\n'.join(parts) + '\n'
        f = open(_NK_RADAR_TMP, 'w')
        try:
            f.write(data)
        finally:
            f.close()
        renamed = False
        if os is not None:
            try:
                os.rename(_NK_RADAR_TMP, _NK_RADAR_FILE)
                renamed = True
            except Exception:
                renamed = False
        if not renamed:
            f = open(_NK_RADAR_FILE, 'w')
            try:
                f.write(data)
            finally:
                f.close()
    except Exception:
        pass


def _nk_radar_start():
    try:
        if globals().get('_nk_radar_timer'):
            _nk_radar_tick()
            return True
        level = clientApi.GetLevelId()
        local = clientApi.GetLocalPlayerId()
        if not level or not local:
            _nk_radar_status('waiting-level')
            return False
        factory = clientApi.GetEngineCompFactory()
        game = factory.CreateGame(level)
        enum = clientApi.GetMinecraftEnum()
        if factory is None or game is None or enum is None:
            _nk_radar_status('waiting-api')
            return False
        globals()['_nk_factory'] = factory
        globals()['_nk_game'] = game
        globals()['_nk_level'] = level
        globals()['_nk_local'] = local
        globals()['_nk_enum'] = enum
        tid = game.AddRepeatedTimer(0.1, _nk_radar_tick)
        if tid is None:
            _nk_radar_status('timer-failed')
            return False
        globals()['_nk_radar_timer'] = tid
        _nk_radar_tick()
        _nk_radar_status('started level=%s local=%s timer=%s' % (level, local, tid))
        return True
    except Exception as e:
        _nk_radar_status('start-error ' + repr(e))
        return False


if clientApi is not None:
    _nk_radar_start()
else:
    _nk_radar_status('import-failed')
