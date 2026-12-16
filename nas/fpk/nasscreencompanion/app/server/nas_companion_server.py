#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
NAS 屏幕伴侣 —— 飞牛应用中心版后端服务（nasscreencompanion）。

一个进程、两个对外面，权限模型完全不同，因此物理隔离：

  1. 管理面（Unix Socket，默认 ${TRIM_APPDEST}/app.sock）
     对接飞牛统一网关。浏览器从 fnOS 桌面点开应用后，网关校验登录态再把
     请求转发到这个 Socket，并带上 X-Trim-Userid / X-Trim-Isadmin /
     X-Trim-Username。Socket 权限 0600，root 与所属用户可以连接；
     管理头信任依赖安装用户与父目录权限，不能抵御同用户进程伪造。
     网关会带前缀 /app/nasscreencompanion，这里做前缀归一化。

  2. 遥测面（TCP，默认 0.0.0.0:8798）
     给 ESP32-P4 开发板轮询。严格只读，不含任何管理动作，
     默认要求配对令牌（auth_mode=pairing）。

刻意不做的事：
  * 不监听、不探测、不改动 8799 —— 那是开发版采集器（SSH + systemd）的端口，
    两者可以并存，本服务遇到端口冲突只会报错退出，绝不 kill 别人的进程；
  * 不写 /usr/local/bin、不装 systemd 单元、不需要 NAS 管理员密码；
  * 采集层只读 /proc、/sys、statvfs 与 docker.sock —— Docker Socket 默认关闭。

用法：
  python3 nas_companion_server.py --serve
  python3 nas_companion_server.py --check-port 8798     # 端口冲突检测（给 cmd/install_init 用）
  python3 nas_companion_server.py --selftest            # 不起服务，自检配置与采集
"""

import argparse
import base64
import copy
import contextlib
import errno
import fcntl
import hashlib
import hmac
import json
import os
import secrets
import shutil
import signal
import socket
import socketserver
import ssl
import stat
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
from email.utils import parsedate_to_datetime
from http.server import BaseHTTPRequestHandler, HTTPServer

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import docker_api  # Reap the inherited reader even while collection is disabled.

from fnos_collector import (                       # noqa: E402
    CompanionCollector, MODULE_ORDER, PROTO_VERSION, ST_OK, ST_STALE,
    _current_user, probe_capabilities,
)

APPNAME = "nasscreencompanion"
APPVER = os.environ.get("TRIM_APPVER") or "1.2.11"   # manifest 里的 version 由应用中心经 TRIM_APPVER 注入；这个默认值给开发模式兜底
GATEWAY_PREFIX = "/app/" + APPNAME
SOCKET_NAME = "app.sock"                 # 必须位于 target 目录（网关要求）
LOG_TAIL = 400                           # 内存里保留的日志行数（供管理页看）


class BadRequest(Exception):
    """请求体本身不合法（缺 Content-Length / 超限 / 不是 JSON 对象）。

    以前 `_read_json()` 把这些情况一律当成 `{}`，于是 `/api/config` 回
    `{"ok":true,"changed":[]}`（管理页打印"已保存"、实际一条没改），
    `/api/collector/docker` 更是把容器采集**静默关掉并持久化**还回 ok ——
    失败报成功比报错更难查（审计 M33）。坏请求是客户端错误，走 400。
    """


class ConfigError(Exception):
    """配置校验没过。

    以前这里是把错误信息塞进 `_apply_config()` 的第一个返回值（也就是 `changed`），
    接口再回 `{"ok": true, "changed": ["hist_len 必须在 30~3600 之间"]}`——**前端拿到的
    是一次"成功保存"**，管理页会把它当成字段名显示成「已保存：hist_len 必须在 30~3600
    之间」，而设置根本没变。校验失败必须走 error 那条路。
    """


PAIR_ATTEMPT_LIMIT = 5                   # 每 IP 每窗口的配对尝试次数
PAIR_ATTEMPT_WINDOW = 300.0
PAIR_ATTEMPT_MAX_IPS = 1024              # 活跃来源 IP 上限，防伪造来源耗尽内存

DEFAULT_CONFIG = {
    "_revision": 0,
    "bind": "0.0.0.0",
    "port": 8798,
    "interval": 1.0,
    "hist_len": 300,
    "docker_enabled": False,             # Docker Socket 不是只读权限，默认关
    "tls_enabled": True,                 # 遥测面默认 HTTPS（方案要求，不允许静默明文）
    "auth_mode": "pairing",              # pairing | lan
    "devices": [],                       # [{name, sha256, last4, added_at, last_seen, last_ip}]
}


# ---------------------------------------------------------------- 路径

def app_dest():
    """target 目录：网关要求的 app.sock 必须放这里。"""
    return os.environ.get("TRIM_APPDEST") or os.path.dirname(
        os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def pkg_var():
    """运行数据目录（fd -> @appdata）。"""
    return os.environ.get("TRIM_PKGVAR") or os.path.join(app_dest(), "var")


def pkg_etc():
    return os.environ.get("TRIM_PKGETC") or os.path.join(app_dest(), "etc")


def cfg_path():
    return os.path.join(pkg_var(), "config.json")


def socket_path():
    return os.path.join(app_dest(), SOCKET_NAME)


# ---------------------------------------------------------------- TLS
#
# 遥测面默认走 HTTPS：开发板拿到的是"这台 NAS 的整体负载画像"，明文广播在
# 局域网上不合适。TLS 材料和配对令牌是两件事——令牌证明"这台板子被允许读"，
# 证书指纹证明"对面确实是那台 NAS"，两者都做。
#
# 自签证书在首次启动时生成，指纹由管理页展示，配对时由用户确认后固定在板子里；
# 板子不做 CA 链校验（局域网没有公共域名），只认这一枚指纹。校验没有被关掉，
# 只是信任的锚点从公共 CA 换成了用户当面确认过的那一枚证书。

TLS_DIRNAME = "tls"
CERT_DAYS = 3650                       # 十年：这是自签设备证书，不是公开站点证书


def tls_dir():
    return os.path.join(pkg_var(), TLS_DIRNAME)


def tls_cert_path():
    return os.path.join(tls_dir(), "server.crt")


def tls_key_path():
    return os.path.join(tls_dir(), "server.key")


def pem_fingerprint(path):
    """从 PEM 第一段证书直接算 SHA-256 指纹，返回 AA:BB:… 形式。

    刻意不调 openssl：这条路径要在"openssl 装不上/被裁掉"的机器上也说得清楚
    "证书到底长什么样"，而 DER 哈希用标准库就够了。
    """
    try:
        with open(path, "r", encoding="ascii", errors="replace") as f:
            body = f.read()
    except OSError:
        return None
    chunks = []
    inside = False
    for line in body.splitlines():
        if line.startswith("-----BEGIN CERTIFICATE"):
            inside = True
            continue
        if line.startswith("-----END CERTIFICATE"):
            break
        if inside:
            chunks.append(line.strip())
    if not chunks:
        return None
    try:
        der = base64.b64decode("".join(chunks))
    except Exception:                              # noqa: BLE001
        return None
    return ":".join("%02X" % b for b in hashlib.sha256(der).digest())


def _openssl_bin():
    for cand in ("/usr/bin/openssl", "/bin/openssl", "/usr/local/bin/openssl"):
        if os.path.exists(cand):
            return cand
    return shutil.which("openssl")


def read_cert_meta(path):
    """用 openssl 读 subject / notAfter。读不到就返回 (None, None, None)。

    读证书失败不是致命问题（指纹那条路不依赖 openssl），所以这里一律软失败。
    """
    exe = _openssl_bin()
    if not exe:
        return None, None, None
    try:
        proc = subprocess.run([exe, "x509", "-in", path, "-noout", "-subject", "-enddate"],
                              capture_output=True, text=True, timeout=15)
    except Exception:                              # noqa: BLE001
        return None, None, None
    if proc.returncode != 0:
        return None, None, None
    subject = not_after = None
    for line in (proc.stdout or "").splitlines():
        if line.startswith("subject="):
            subject = line[len("subject="):].strip()
        elif line.startswith("notAfter="):
            not_after = line[len("notAfter="):].strip()
    epoch = None
    if not_after:
        try:
            epoch = parsedate_to_datetime(not_after).timestamp()
        except Exception:                          # noqa: BLE001
            epoch = None
    return subject, not_after, epoch


def _local_ips():
    """本机 IPv4 列表，只用于写进证书 SAN，不发任何包。"""
    ips = set()
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            ips.add(info[4][0])
    except OSError:
        pass
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            # 连一个不可路由的地址只为让内核挑出口网卡；UDP connect 不发包
            s.connect(("192.0.2.1", 9))
            ips.add(s.getsockname()[0])
        finally:
            s.close()
    except OSError:
        pass
    return sorted(ip for ip in ips if ip and ip != "0.0.0.0")


def generate_self_signed():
    """Validate a private candidate, then replace with recoverable old files.

    The lock serializes cooperating generators. Two file replacements are not
    a power-loss transaction; a failed rollback retains private backups.
    """
    exe = _openssl_bin()
    if not exe:
        return False, "系统里找不到 openssl，无法生成自签证书"
    stage = None
    keep_backup = False
    result = None
    try:
        os.makedirs(tls_dir(), exist_ok=True)
        os.chmod(tls_dir(), 0o700)
        with open(os.path.join(tls_dir(), ".generate.lock"), "a+b") as lock:
            os.chmod(lock.name, 0o600)
            fcntl.flock(lock.fileno(), fcntl.LOCK_EX)
            stage = tempfile.mkdtemp(prefix=".candidate-", dir=tls_dir())
            cert = os.path.join(stage, "server.crt")
            key = os.path.join(stage, "server.key")
            host = (socket.gethostname() or "nas").strip() or "nas"
            cn = host.replace("/", "_").replace(" ", "_")
            san = ["DNS:%s" % cn, "DNS:localhost", "IP:127.0.0.1", "IP:::1"]
            san += ["IP:%s" % ip for ip in _local_ips()]
            base = [exe, "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                    "-keyout", key, "-out", cert,
                    "-days", str(CERT_DAYS), "-subj", "/CN=%s" % cn]
            # Older openssl may lack -addext. Both attempts remain private.
            valid = False
            for cmd in (base + ["-addext", "subjectAltName=" + ",".join(san)], base):
                for candidate in (cert, key):
                    if os.path.exists(candidate):
                        os.unlink(candidate)
                proc = subprocess.run(cmd, capture_output=True, text=True, timeout=180)
                if proc.returncode != 0:
                    continue
                os.chmod(key, 0o600)
                os.chmod(cert, 0o644)
                ctx, error = load_ssl_context({"cert": cert, "key": key})
                _, _, expiry = read_cert_meta(cert)
                if ctx is not None and pem_fingerprint(cert) and expiry is not None and expiry > time.time():
                    valid = True
                    break
            if not valid:
                return False, "候选证书或私钥校验失败"
            pairs = [(cert, tls_cert_path()), (key, tls_key_path())]
            backups = {}
            for index, (_, target) in enumerate(pairs):
                if os.path.lexists(target):
                    if not stat.S_ISREG(os.lstat(target).st_mode):
                        raise OSError("TLS target is not a regular file")
                    backup = os.path.join(stage, "backup-%d" % index)
                    shutil.copy2(target, backup)
                    backups[target] = backup
            replaced = []
            try:
                for candidate, target in pairs:
                    os.replace(candidate, target)
                    replaced.append(target)
            except BaseException:
                for target in reversed(replaced):
                    try:
                        if target in backups:
                            os.replace(backups[target], target)
                        else:
                            os.unlink(target)
                    except OSError:
                        keep_backup = True
                if not keep_backup:
                    raise
            if keep_backup:
                result = (False, "TLS替换及恢复失败，私有候选目录保留，需检查恢复")
            else:
                result = (True, "已生成并校验自签证书")
    except Exception as exc:
        result = (False, "TLS生成或替换失败（%s）" % type(exc).__name__)
    finally:
        if stage is not None and not keep_backup:
            try:
                shutil.rmtree(stage)
            except OSError:
                # 清理失败不能吞掉正在传播的异常；成功路径则降级为失败。
                if result is not None and result[0]:
                    result = (False, "TLS私有候选目录清理失败，需检查")
    return result


def prepare_tls(regen=False):
    """确保证书可用，返回一份状态字典（永远返回，不抛）。"""
    info = {
        "configured": True,                  # 调用方按 cfg["tls_enabled"] 决定要不要调
        "enabled": False,
        "cert": tls_cert_path(),
        "key": tls_key_path(),
        "fingerprint": None,
        "subject": None,
        "not_after": None,
        "generated": False,
        "error": None,
    }
    missing = not (os.path.exists(tls_cert_path()) and os.path.exists(tls_key_path()))
    if regen or missing:
        ok, msg = generate_self_signed()
        info["generated"] = ok
        if not ok:
            info["error"] = "生成自签证书失败：%s" % msg
            return info
        log("TLS：%s", msg)

    subject, not_after, epoch = read_cert_meta(tls_cert_path())
    if epoch is not None and epoch < time.time():
        # 过期证书会让板子那边的校验直接失败，静默换一张并说清楚
        log("TLS：证书已于 %s 过期，正在重新生成", not_after)
        ok, msg = generate_self_signed()
        info["generated"] = ok
        if not ok:
            info["error"] = "证书已过期且重新生成失败：%s" % msg
            return info
        subject, not_after, epoch = read_cert_meta(tls_cert_path())

    ctx, error = load_ssl_context(info)
    if ctx is None:
        info["error"] = "证书与私钥校验失败"
        return info
    fp = pem_fingerprint(tls_cert_path())
    if not fp:
        info["error"] = "证书文件存在但读不出指纹（%s）" % tls_cert_path()
        return info
    info.update({"enabled": True, "fingerprint": fp,
                 "subject": subject, "not_after": not_after})
    return info


def load_ssl_context(info):
    """把证书装进 SSLContext。失败返回 (None, 原因)。"""
    try:
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.minimum_version = ssl.TLSVersion.TLSv1_2
        ctx.load_cert_chain(info["cert"], info["key"])
        return ctx, None
    except Exception as exc:                       # noqa: BLE001
        return None, "%s: %s" % (type(exc).__name__, exc)


def load_active_tls(info):
    """Capture the public identity under the cooperating generator's lock.

    Keep this immutable snapshot alongside the context; disk regeneration is
    pending until the service restarts. Non-cooperating writers are not covered.
    """
    try:
        if not all(os.path.isfile(info[p]) for p in ("cert", "key")):
            return None, "TLS材料不存在"
        with open(os.path.join(os.path.dirname(info["cert"]), ".generate.lock"), "a+b") as lock:
            os.chmod(lock.name, 0o600)
            fcntl.flock(lock.fileno(), fcntl.LOCK_SH)
            ctx, error = load_ssl_context(info)
            if ctx is None:
                return None, "TLS证书对加载失败"
            with open(info["cert"], "r", encoding="ascii") as cert:
                pem = cert.read(64 * 1024 + 1)
            if len(pem) > 64 * 1024:
                return None, "TLS证书超过身份预算"
            der = ssl.PEM_cert_to_DER_cert(pem)
            fingerprint = ":".join("%02X" % b for b in hashlib.sha256(der).digest())
            subject, not_after, expiry = read_cert_meta(info["cert"])
            if expiry is None or expiry <= time.time():
                return None, "TLS证书有效期不可用"
            info.update(cert_pem=pem, fingerprint=fingerprint,
                        subject=subject, not_after=not_after)
            return ctx, None
    except Exception as exc:                       # noqa: BLE001
        return None, "TLS身份快照失败（%s）" % type(exc).__name__


# ---------------------------------------------------------------- 日志

class Log:
    """写文件 + stderr，并在内存里留一份尾巴给管理页。"""

    def __init__(self, path, tail=LOG_TAIL):
        self.path = path
        self.tail = tail
        self._lines = []
        self._lock = threading.Lock()
        self.stop_requested = threading.Event()

    def __call__(self, fmt, *args):
        msg = fmt % args if args else fmt
        line = "%s %s" % (time.strftime("%Y-%m-%d %H:%M:%S"), msg)
        with self._lock:
            self._lines.append(line)
            if len(self._lines) > self.tail:
                del self._lines[:len(self._lines) - self.tail]
            try:
                if os.path.exists(self.path) and os.path.getsize(self.path) > 2 * 1024 * 1024:
                    os.replace(self.path, self.path + ".1")
                with open(self.path, "a", encoding="utf-8") as f:
                    f.write(line + "\n")
            except Exception:                      # noqa: BLE001 - 日志失败不能拖垮服务
                pass
        try:
            sys.stderr.write(line + "\n")
            sys.stderr.flush()
        except Exception:                          # noqa: BLE001
            pass

    def lines(self, n=200):
        with self._lock:
            return list(self._lines[-n:])


log = Log(os.path.join(pkg_var(), "service.log"))


# ---------------------------------------------------------------- 配置

def _config_bool(value, key):
    if isinstance(value, bool):
        return value
    if isinstance(value, (str, int)) and not isinstance(value, bool):
        text = str(value).strip().lower()
        if text in ("1", "true", "yes", "on"):
            return True
        if text in ("0", "false", "no", "off"):
            return False
    raise ConfigError("%s 取值非法" % key)


INTERVAL_MIN_S = 0.05
INTERVAL_MAX_S = 60.0


def _config_number(value, key, cast, lo, hi):
    """启动校验和热更新共用的数字规则；bool 与截断的小数都不接受。"""
    try:
        if isinstance(value, bool) or not isinstance(value, (int, float, str)):
            raise ValueError
        result = cast(value)
        if cast is int and isinstance(value, float) and result != value:
            raise ValueError
        if not lo <= result <= hi:
            raise ValueError
    except (TypeError, ValueError, OverflowError):
        raise ConfigError("%s 取值非法或超出范围" % key) from None
    return result


def _validate_startup_config(cfg):
    """Validate before constructing collectors/listeners; never repair bad auth/TLS."""
    for key, cast, lo, hi in (("interval", float, INTERVAL_MIN_S, INTERVAL_MAX_S),
                              ("hist_len", int, 30, 3600),
                              ("port", int, 1, 65535)):
        cfg[key] = _config_number(cfg[key], key, cast, lo, hi)
    for key in ("tls_enabled", "docker_enabled"):
        cfg[key] = _config_bool(cfg[key], key)
    if not isinstance(cfg["bind"], str) or not cfg["bind"].strip() or "\0" in cfg["bind"]:
        raise ConfigError("bind 取值非法")
    cfg["bind"] = cfg["bind"].strip()
    if cfg["auth_mode"] not in ("pairing", "lan"):
        raise ConfigError("auth_mode 取值非法")
    if not isinstance(cfg["devices"], list):
        raise ConfigError("devices 必须是数组")
    for device in cfg["devices"]:
        if not isinstance(device, dict):
            raise ConfigError("devices 成员必须是对象")
        digest = device.get("sha256")
        if (not isinstance(digest, str) or len(digest) != 64 or
                any(c not in "0123456789abcdef" for c in digest)):
            raise ConfigError("devices 令牌哈希非法")
        if any(k in device and not isinstance(device[k], str) for k in ("name", "last4", "last_ip")):
            raise ConfigError("devices 元数据非法")
    revision = cfg.get("_revision", 0)
    if type(revision) is not int or revision < 0:
        raise ConfigError("配置修订号非法")
    return cfg


def load_config():
    cfg = copy.deepcopy(DEFAULT_CONFIG)
    try:
        with open(cfg_path(), "r", encoding="utf-8") as f:
            stored = json.load(f)
        if not isinstance(stored, dict):
            raise ConfigError("config.json 必须是 JSON 对象")
        for k, v in stored.items():
            if k in DEFAULT_CONFIG:
                cfg[k] = v
    except FileNotFoundError:
        pass
    except (OSError, ValueError) as exc:
        # Do not include configuration values or JSON snippets in diagnostics.
        message = "配置读取失败，保留原文件并停止启动（%s）" % type(exc).__name__
        log(message)
        raise ConfigError(message) from None
    # Explicit environment overrides are validated too; invalid/empty is not unset.
    for env, key in (("TRIM_SERVICE_PORT", "port"), ("NSC_BIND", "bind"),
                     ("NSC_INTERVAL", "interval"), ("NSC_HIST", "hist_len"),
                     ("NSC_AUTH", "auth_mode"), ("NSC_DOCKER", "docker_enabled"),
                     ("NSC_TLS", "tls_enabled")):
        if env in os.environ:
            cfg[key] = os.environ[env]
    try:
        return _validate_startup_config(cfg)
    except ConfigError as exc:
        log("配置校验失败，保留原文件并停止启动：%s", exc)
        raise


@contextlib.contextmanager
def config_write_lock(path):
    fd = os.open(path + ".lock", os.O_RDWR | os.O_CREAT | os.O_NOFOLLOW, 0o600)
    with os.fdopen(fd, "a") as lock:
        if not stat.S_ISREG(os.fstat(lock.fileno()).st_mode):
            raise ConfigError("配置锁不是普通文件")
        fcntl.flock(lock.fileno(), fcntl.LOCK_EX)
        yield


def save_config(cfg):
    """Cooperative revision CAS plus a private atomic replacement candidate."""
    path = cfg_path()
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with config_write_lock(path):
        expected = cfg.get("_revision", 0)
        try:
            with open(path, "r", encoding="utf-8") as f:
                current = json.load(f)
        except FileNotFoundError:
            current = {}
        revision = current.get("_revision", 0) if isinstance(current, dict) else None
        if type(expected) is not int or expected < 0 or type(revision) is not int or revision < 0:
            raise ConfigError("配置修订号非法")
        if revision != expected:
            raise ConfigError("配置已由其他写入者更新，请重新加载后重试")
        candidate = dict(cfg, _revision=revision + 1)
        fd, tmp = tempfile.mkstemp(prefix=".config-", suffix=".tmp", dir=os.path.dirname(path))
        try:
            with os.fdopen(fd, "w", encoding="utf-8") as f:
                fd = None  # The stream now owns the descriptor.
                json.dump(candidate, f, ensure_ascii=False, indent=2)
                f.flush()
                os.fsync(f.fileno())
            os.replace(tmp, path)
        finally:
            if fd is not None:
                os.close(fd)
            try:
                os.unlink(tmp)
            except FileNotFoundError:
                pass
        cfg["_revision"] = candidate["_revision"]


# ---------------------------------------------------------------- 运行状态

def is_private_ip(ip):
    """仅用于 auth_mode=lan 的放行判断（RFC1918 / 回环 / 链路本地）。"""
    try:
        parts = [int(p) for p in ip.split(".")]
    except (ValueError, AttributeError):
        return False
    if len(parts) != 4 or any(p < 0 or p > 255 for p in parts):
        return False
    a, b = parts[0], parts[1]
    return (a == 10 or a == 127 or (a == 172 and 16 <= b <= 31)
            or (a == 192 and b == 168) or (a == 169 and b == 254))


def _token_hash(token):
    import hashlib
    return hashlib.sha256(("nsc:" + token).encode("utf-8")).hexdigest()


class State:
    """服务运行态：配置 + 采集器 + 配对。"""

    def __init__(self, cfg):
        self.cfg = cfg
        self.started_at = time.time()
        self.collector = CompanionCollector(
            interval=cfg["interval"], hist_len=cfg["hist_len"],
            docker_enabled=bool(cfg["docker_enabled"]),
        )
        self.collector.hostname = socket.gethostname()
        self.pending_pair = None               # {"code":..., "expires":..., "created":...}
        self.pair_attempts = {}                # ip -> [ts, ...]
        self.socket_error = None               # 管理面 Socket 绑定失败时的原因
        self.tls = {}                          # prepare_tls() 的结果，绑定后填充
        self._lock = threading.Lock()
        self.stop_requested = threading.Event()

    # ---- 配对
    def new_pair_code(self, ttl=300):
        code = "%06d" % secrets.randbelow(1000000)
        with self._lock:
            self.pending_pair = {"code": code, "created": time.time(), "expires": time.time() + ttl}
        log("已生成配对码（%d 秒内有效）", ttl)
        return code, ttl

    def cancel_pair_code(self):
        with self._lock:
            had = self.pending_pair is not None
            self.pending_pair = None
        return had

    def pair_allowed(self, ip):
        now = time.time()
        with self._lock:
            attempts = self.pair_attempts
            for key, stamps in list(attempts.items()):
                fresh = [t for t in stamps if now - t < PAIR_ATTEMPT_WINDOW]
                if fresh:
                    attempts[key] = fresh
                else:
                    del attempts[key]
            hist = attempts.get(ip, [])
            if len(hist) >= PAIR_ATTEMPT_LIMIT:
                return False, PAIR_ATTEMPT_WINDOW - (now - hist[0])
            if ip not in attempts and len(attempts) >= PAIR_ATTEMPT_MAX_IPS:
                oldest = min(attempts, key=lambda key: attempts[key][-1])
                del attempts[oldest]
            hist.append(now)
            attempts[ip] = hist
        return True, 0

    def try_pair(self, code, name, ip):
        with self._lock:
            pend = self.pending_pair
            if not pend:
                return None, "没有正在进行的配对，请先在 NAS 管理页生成配对码"
            if time.time() > pend["expires"]:
                self.pending_pair = None
                return None, "配对码已过期，请重新生成"
            if (not isinstance(code, str) or len(code) != 6 or
                    not all("0" <= c <= "9" for c in code) or
                    not hmac.compare_digest(code, pend["code"])):
                return None, "配对码不正确"
            # name 是客户端可控的自由文本；数字/对象会抛 TypeError，数组还会被
            # 原样写进 devices[].name，让下次启动的配置校验失败。先卡类型再截断。
            if name is not None and not isinstance(name, str):
                return None, "设备名必须是字符串"
            token = secrets.token_urlsafe(24)
            dev = {
                "name": (name or "未命名设备")[:40],
                "sha256": _token_hash(token),
                "last4": token[-4:],
                "added_at": int(time.time()),
                "last_seen": 0,
                "last_ip": ip,
            }
            candidate = dict(self.cfg)
            candidate["devices"] = self.cfg["devices"] + [dev]
            save_config(candidate)
            self.cfg.update(candidate)
            self.pending_pair = None          # 持久化成功后一次性消费
        log("新设备已配对：%s（%s）", dev["name"], ip)
        return token, None

    def revoke(self, last4_or_name):
        with self._lock:
            before = len(self.cfg["devices"])
            devices = [d for d in self.cfg["devices"]
                       if not (d.get("last4") == last4_or_name or d.get("name") == last4_or_name)]
            removed = before - len(devices)
            if removed:
                candidate = dict(self.cfg)
                candidate["devices"] = devices
                save_config(candidate)
                self.cfg.update(candidate)
        if removed:
            log("已撤销 %d 个设备令牌", removed)
        return removed

    def check_token(self, token):
        if not token:
            return False, None
        h = _token_hash(token)
        with self._lock:
            for d in self.cfg["devices"]:
                if hmac.compare_digest(d.get("sha256", ""), h):
                    d["last_seen"] = int(time.time())
                    return True, d
        return False, None

    def note_seen(self, device, ip):
        with self._lock:
            # A request authenticated before revoke must not resurrect its detached record.
            if device is not None and any(d is device for d in self.cfg["devices"]):
                device["last_ip"] = ip
                device["_dirty"] = True

    def management_snapshot(self):
        with self._lock:
            return ({k: copy.deepcopy(v) for k, v in self.cfg.items() if k not in ("devices", "_revision")},
                    [{k: copy.deepcopy(v) for k, v in d.items() if k not in ("sha256", "_dirty")}
                     for d in self.cfg["devices"]],
                    dict(self.pending_pair) if self.pending_pair else None)

    def flush(self):
        try:
            with self._lock:
                # 没有设备状态变化就不重写配置：关机时的无谓写入会提升修订号，
                # 一旦磁盘/权限出错还会把正常停止判成失败。
                if not any(d.get("_dirty") for d in self.cfg["devices"]):
                    return True
                candidate = dict(self.cfg)
                candidate["devices"] = [{k: v for k, v in d.items() if k != "_dirty"}
                                        for d in self.cfg["devices"]]
                save_config(candidate)
                self.cfg["_revision"] = candidate.get("_revision", 0)
                for d in self.cfg["devices"]:
                    d.pop("_dirty", None)
            return True
        except Exception as exc:                   # noqa: BLE001
            log("配置落盘失败：%s: %s", type(exc).__name__, exc)
            return False


# ---------------------------------------------------------------- HTTP

def json_bytes(obj):
    return json.dumps(obj, ensure_ascii=False, separators=(",", ":")).encode("utf-8")


class Handler(BaseHTTPRequestHandler):
    server_version = "nasscreencompanion/" + APPVER
    protocol_version = "HTTP/1.1"

    # ---- 基础
    def address_string(self):
        try:
            return self.client_address[0] or "-"
        except (TypeError, IndexError):
            return "-"                             # AF_UNIX 的 client_address 是空串

    def log_message(self, fmt, *args):
        # Never log query credentials; routine polling does not need an access entry.
        path = urllib.parse.urlsplit(getattr(self, "path", "")).path
        if path in ("/api/v1/status", "/api/v1/history") and len(args) > 1 and str(args[1]) == "200":
            return
        log("%s %s %s", self.address_string(), getattr(self, "command", "-"), path)

    @property
    def is_unix(self):
        return getattr(self.server, "is_unix", False)

    @property
    def is_tls(self):
        """这条连接是不是 TLS。

        直接看套接字类型，不额外打标记：TLS 连接是 wrap_socket 出来的
        SSLSocket，明文连接是 accept 出来的普通 socket。socket.socket 有
        __slots__，本来也没法往上面挂自定义属性。
        """
        return isinstance(self.request, ssl.SSLSocket)

    @property
    def is_plain_bootstrap(self):
        """遥测面上的**明文**连接。

        板子第一次连接时还不知道该信任哪张证书，没法直接建 TLS；所以遥测端口
        用首字节分派（见 ThreadedHTTPServer.get_request）额外接受明文，但明文
        连接**只能**读 /api/v1/identity 取证书，其余一律拒绝——不然这个口子就
        成了绕过 TLS 和令牌的旁路。管理面走 Unix Socket，与这里无关。

        只在本面**确实启用了 TLS** 时才算引导连接：配置里把 TLS 关掉时（明文
        排障模式）整个遥测面本来就是明文的，那时不该把功能砍到只剩 identity。
        """
        if self.is_unix or self.is_tls:
            return False
        return getattr(self.server, "ssl_context", None) is not None

    def _send(self, code, body, ctype="application/json; charset=utf-8", extra=None):
        if isinstance(body, (dict, list)):
            body = json_bytes(body)
        elif isinstance(body, str):
            body = body.encode("utf-8")
        # Retire healthy keep-alive connections through a complete HTTP response
        # before the absolute timer interrupts them. The hard bound still covers
        # handshakes, slow requests and handlers that never finish.
        context = getattr(self.server, "_connection_context", None)
        deadline = getattr(context, "deadline", None)
        if deadline is not None:
            reserve = min(HTTP_IDLE_TIMEOUT_S, self.server.connection_timeout_s / 2)
            if time.monotonic() >= deadline - reserve:
                self.close_connection = True
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        if getattr(self, "close_connection", False):
            self.send_header("Connection", "close")
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            try:
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass

    def _err(self, code, msg):
        self._send(code, {"ok": False, "error": msg})

    def _body_length(self, limit):
        """Only an unambiguous decimal Content-Length is supported."""
        if self.headers.get_all("Transfer-Encoding"):
            raise BadRequest("不支持 Transfer-Encoding")
        lengths = self.headers.get_all("Content-Length", [])
        if len(lengths) > 1:
            raise BadRequest("Content-Length 不得重复")
        if not lengths:
            return 0
        raw = lengths[0].strip()
        if not raw or any(c < "0" or c > "9" for c in raw):
            raise BadRequest("Content-Length 必须为十进制非负整数")
        # Avoid unbounded integer conversion, including long zero prefixes.
        digits = raw.lstrip("0") or "0"
        if len(digits) > len(str(limit)):
            raise BadRequest("请求体过大")
        n = int(digits)
        if n > limit:
            raise BadRequest("请求体过大")
        return n

    def _read_json(self, limit=64 * 1024, allow_empty=False):
        """读 JSON 请求体；坏输入抛 BadRequest（do_POST 统一回 400，见 M33）。

        allow_empty=True 只给"请求体可选"的端点用（/api/pairing/new 的 ttl 有默认值）：
        没有体是合法的，但**有体却是坏的**仍然是 400。
        """
        n = self._body_length(limit)
        if n == 0:
            if allow_empty:
                return {}
            raise BadRequest("缺少请求体")
        data = self.rfile.read(n)
        if len(data) != n:
            raise BadRequest("请求体不完整（读到 %d / 声明 %d 字节）" % (len(data), n))
        try:
            body = json.loads(data.decode("utf-8"))
        except Exception:                          # noqa: BLE001
            raise BadRequest("请求体不是合法 JSON")
        if not isinstance(body, dict):
            raise BadRequest("请求体必须是 JSON 对象")
        return body

    # ---- 管理鉴权：0600 限 root/所属用户；身份头仍依赖安装身份和目录信任。
    def _gateway_user(self):
        uid = (self.headers.get("X-Trim-Userid") or "").strip()
        isadmin = (self.headers.get("X-Trim-Isadmin") or "").strip().lower()
        return (uid, isadmin in ("1", "true", "yes"))

    def _require_admin(self):
        if not self.is_unix:
            self._err(403, "管理接口只能通过飞牛统一网关访问")
            return None
        uid, isadmin = self._gateway_user()
        if not uid:
            self._err(403, "缺少网关身份头，请从 fnOS 桌面打开本应用")
            return None
        if not isadmin:
            self._err(403, "该操作需要管理员账号")
            return None
        return uid

    # ---- 遥测鉴权
    def _telemetry_ok(self):
        with self.server.state._lock:
            mode = self.server.state.cfg.get("auth_mode", "pairing")
        if mode == "lan":
            ok = is_private_ip(self.address_string())
            return ok, "仅允许内网地址访问" if not ok else None, None
        auth = self.headers.get("Authorization") or ""
        token = ""
        if auth.lower().startswith("bearer "):
            token = auth[7:].strip()
        if not token:
            token = self.headers.get("X-Token") or ""
        # 审计 B04：不再接受 ?token= 回退——令牌进 URL 会留在访问日志与代理记录里；
        # 固件与管理 UI 本来就只发 X-Token 头（legacy fnos-agent.py 不受影响）。
        ok, dev = self.server.state.check_token(token)
        if not ok:
            return False, ("未配对：请在 NAS 管理页生成配对码，"
                           "或在设备上调用 POST /api/v1/pair 换取令牌"), None
        self.server.state.note_seen(dev, self.address_string())
        return True, None, dev

    # ---- 路由
    def _normalize(self):
        p = urllib.parse.urlparse(self.path)
        path = p.path or "/"
        if path == GATEWAY_PREFIX:
            path = "/"
        elif path.startswith(GATEWAY_PREFIX + "/"):
            path = path[len(GATEWAY_PREFIX):]
        return path, urllib.parse.parse_qs(p.query)

    def do_HEAD(self):
        self.do_GET()

    def _bootstrap_guard(self, path):
        """明文引导连接只放行 /api/v1/identity，其它一律 403。

        放在 do_GET/do_POST 的最前面，而不是塞进各个路由里：路由以后还会增加，
        拦在入口才能保证新加的路由不会顺着这个口子漏出去。
        """
        if not self.is_plain_bootstrap:
            return False
        if self.command in ("GET", "HEAD") and path == "/api/v1/identity":
            return False
        self._err(403, "这个端口上只有 /api/v1/identity 接受明文连接；"
                       "其余接口都要走 HTTPS（证书在 identity 里）")
        return True

    def do_GET(self):
        try:
            self._body_length(0)
        except BadRequest as exc:
            self.close_connection = True
            return self._err(400, str(exc))
        path, q = self._normalize()
        if self._bootstrap_guard(path):
            return
        try:
            self._route_get(path, q)
        except Exception as exc:                   # noqa: BLE001
            log("处理 %s 出错：%s: %s", path, type(exc).__name__, exc)
            # 审计 B13：异常细节只进日志，不回显给客户端
            self._err(500, "内部错误（详见 NAS 日志）")

    def do_POST(self):
        # Auth/unknown/no-body routes may leave bytes unread. Never reinterpret
        # those bytes as a subsequent request, including after an early error.
        self.close_connection = True
        try:
            self._body_length(64 * 1024)
        except BadRequest as exc:
            return self._err(400, str(exc))
        path, q = self._normalize()
        if self._bootstrap_guard(path):
            return
        try:
            self._route_post(path, q)
        except BadRequest as exc:
            # 请求体的问题 = 客户端的问题（审计 M33）
            self._err(400, str(exc))
        except Exception as exc:                   # noqa: BLE001
            log("处理 %s 出错：%s: %s", path, type(exc).__name__, exc)
            self._err(500, "内部错误（详见 NAS 日志）")

    # -- 只读端点（两个面都能访问）
    def _route_get(self, path, q):
        st = self.server.state
        coll = st.collector

        if path in ("/api/v1/health", "/healthz"):
            snap = coll.read_summary(time.time())
            return self._send(200, {
                "ok": True, "app": APPNAME, "ver": APPVER,
                "ts": int(time.time()),
                "age_s": snap["age_s"],
                "host": coll.hostname, "ready": bool(snap.get("ready")),
            })

        if path == "/api/v1/identity":
            # 这个端点在鉴权之前：板子第一次连接时还不知道该信任谁，需要先拿到
            # 证书，由用户在屏幕上和管理页比对指纹后固定下来（TOFU，但由人确认）。
            # 证书本来就是公开信息——任何能发起 TLS 握手的客户端都会收到它，
            # 所以放在这里不泄漏任何新东西。
            #
            # 注意给的是完整 PEM 而不是只给指纹：板子必须**自己**对收到的证书算
            # SHA-256 再显示给用户。如果板子直接显示 JSON 里的 tls_fingerprint，
            # 中间人只要同时伪造证书和这个字段就能骗过肉眼比对。
            tls = getattr(st, "tls", {}) or {}
            # Same generation as the active SSLContext, never reread disk.
            cert_pem = tls.get("cert_pem") if tls.get("enabled") else None
            with st._lock:
                auth_mode = st.cfg.get("auth_mode")
                paired_count = len(st.cfg["devices"])
            payload = {
                "app": APPNAME, "ver": APPVER, "proto": PROTO_VERSION,
                "host": coll.hostname, "uid": os.getuid(),
                "auth_mode": auth_mode,
                "paired_devices": paired_count,
                "tls": bool(tls.get("enabled")),
                "tls_fingerprint": tls.get("fingerprint") if tls.get("enabled") else None,
                "cert_pem": cert_pem,
            }
            if self.is_plain_bootstrap:
                # 明文连接上少说两句：uid / auth_mode / 已配对设备数在明文里谁都
                # 能读，而引导只需要证书。指纹留着——板子要用它自校验一遍自己
                # 算出来的值。
                return self._send(200, {
                    "app": APPNAME, "ver": APPVER, "proto": PROTO_VERSION,
                    "host": coll.hostname,
                    "tls": bool(tls.get("enabled")),
                    "tls_fingerprint": payload["tls_fingerprint"],
                    "cert_pem": cert_pem,
                })
            return self._send(200, payload)

        if path == "/api/v1/pair":
            return self._err(405, "配对请用 POST")

        if path in ("/api/v1/status", "/api/v1/history"):
            if not self.is_unix:
                ok, why, _dev = self._telemetry_ok()
                if not ok:
                    return self._send(401, {"ok": False, "error": why,
                                            "how": "POST /api/v1/pair {\"code\":\"123456\",\"name\":\"lcd\"}"})
            if path == "/api/v1/status":
                frame = coll.read_snapshot()
                return self._send(200, frame.status_body(APPNAME, APPVER, time.time()))
            # `?n=` 让客户端声明"我最多能收多少行"。板子的接收缓冲是 32 KB，
            # 而 hist_len 允许配到 3600（约 151 KB）——不声明的话，超出的部分会被
            # 板子截断，JSON 解析失败，于是它每秒重试一次、曲线回填永远不成功。
            # 只取**最近** n 行（曲线要的是靠后的一段）。不带 n 时行为不变。
            try:
                want = int((q.get("n") or [""])[0])
            except (TypeError, ValueError):
                want = 0
            # 负数会走 read_history 的“全量”分支，恰好触发注释要防的截断重试；
            # 上限也夹到实际历史长度，避免超长响应。
            want = 0 if want <= 0 else min(want, len(coll.history))
            rows = coll.read_history(want)
            return self._send(200, {"cols": ["ts", "cpu", "mem", "rx_kbs", "tx_kbs", "temp_max"],
                                    "rows": rows, "n": len(rows)})

        # -- 管理端点（仅网关）
        if path in ("/", "/index.html"):
            if not self.is_unix:
                return self._err(404, "not found")
            uid, _ = self._gateway_user()
            if not uid:
                return self._err(403, "缺少网关身份头，请从 fnOS 桌面打开本应用")
            return self._send(200, self._admin_html(), "text/html; charset=utf-8")

        if path == "/api/state":
            if self._require_admin() is None:
                return
            cfg, devices, pending = st.management_snapshot()
            snap = coll.read_summary(time.time())
            return self._send(200, {
                "ok": True,
                "app": APPNAME, "ver": APPVER, "proto": PROTO_VERSION,
                "host": coll.hostname,
                "pid": os.getpid(), "uid": os.getuid(), "user": _current_user(),
                "uptime_s": int(time.time() - st.started_at),
                "collector": snap,
                "config": cfg,
                "devices": devices,
                "pairing": ({"expires_in": int(pending["expires"] - time.time())}
                            if pending else None),
                "listen": {"socket": socket_path(), "tcp": "%s:%s" % (cfg["bind"], cfg["port"])},
                "tls": {k: v for k, v in (getattr(st, "tls", {}) or {}).items() if k != "key"},
                "paths": {"appdest": app_dest(), "pkgvar": pkg_var(), "pkgetc": pkg_etc()},
            })

        if path == "/api/probe":
            if self._require_admin() is None:
                return
            return self._send(200, probe_capabilities(
                include_docker=bool(st.cfg.get("docker_enabled"))))

        if path == "/api/diagnostics":
            if self._require_admin() is None:
                return
            return self._send(200, self._diagnostics())

        if path == "/api/logs":
            if self._require_admin() is None:
                return
            return self._send(200, {"ok": True, "lines": log.lines(200)})

        if path == "/api/status-now":
            if self._require_admin() is None:
                return
            return self._send(200, coll.read_snapshot().body)

        # 审计 B13：不回显请求路径
        return self._err(404, "not found")

    # -- 写端点
    def _route_post(self, path, q):
        st = self.server.state

        if path == "/api/v1/pair":
            if self.is_unix:
                return self._err(403, "配对请在遥测端口调用")
            body = self._read_json()
            allowed, wait = st.pair_allowed(self.address_string())
            if not allowed:
                return self._err(429, "尝试过于频繁，请 %d 秒后再试" % int(wait))
            token, why = st.try_pair(body.get("code"), body.get("name"), self.address_string())
            if token is None:
                return self._send(403, {"ok": False, "error": why})
            return self._send(200, {
                "ok": True, "token": token, "app": APPNAME, "proto": PROTO_VERSION,
                "note": "令牌只在本次响应里出现，请写入设备并妥善保存",
                "usage": "Authorization: Bearer <token>",
            })

        if path == "/api/config":
            if self._require_admin() is None:
                return
            body = self._read_json()
            try:
                changed, restart = self._apply_config(body)
            except ConfigError as exc:
                return self._err(400, str(exc))
            return self._send(200, {"ok": True, "changed": changed, "restart_required": restart})

        if path == "/api/pairing/new":
            if self._require_admin() is None:
                return
            body = self._read_json(allow_empty=True)     # ttl 有默认值，体可以不给
            try:
                ttl = max(60, min(1800, int(body.get("ttl") or 300)))
            except (TypeError, ValueError):
                ttl = 300
            code, ttl = st.new_pair_code(ttl)
            return self._send(200, {"ok": True, "code": code, "ttl": ttl})

        if path == "/api/pairing/cancel":
            if self._require_admin() is None:
                return
            return self._send(200, {"ok": True, "cancelled": st.cancel_pair_code()})

        if path == "/api/devices/revoke":
            if self._require_admin() is None:
                return
            body = self._read_json()
            who = body.get("id") or body.get("last4") or body.get("name")
            if not who:
                return self._err(400, "缺少 id")
            return self._send(200, {"ok": True, "removed": st.revoke(who)})

        if path == "/api/collector/docker":
            if self._require_admin() is None:
                return
            body = self._read_json()
            # enabled 必须**明确给出**（审计 M33）：以前 body.get("enabled") 缺字段就是
            # False，于是"请求体坏了"会被当成"用户要关掉容器采集"，还持久化下去。
            if "enabled" not in body:
                return self._err(400, "缺少 enabled 字段（true / false）")
            raw = body["enabled"]
            if isinstance(raw, bool):
                on = raw
            elif isinstance(raw, (int, float)) and raw in (0, 1):
                on = bool(raw)
            elif isinstance(raw, str) and raw.strip().lower() in (
                    "1", "true", "yes", "on", "0", "false", "no", "off"):
                on = raw.strip().lower() in ("1", "true", "yes", "on")
            else:
                return self._err(400, "enabled 取值非法：%r" % (raw,))
            with st._lock:
                candidate = dict(st.cfg)
                candidate["docker_enabled"] = on
                save_config(candidate)
                st.cfg.update(candidate)
                st.collector.docker_enabled = on
            log("容器采集已%s", "开启" if on else "关闭")
            return self._send(200, {"ok": True, "docker_enabled": on})

        if path == "/api/shutdown":
            # 仅供 cmd/main 的优雅停止兜底；不对外暴露（仍是网关+管理员）
            if self._require_admin() is None:
                return
            self._send(200, {"ok": True})
            st.stop_requested.set()
            return

        # 审计 B13：不回显请求路径
        return self._err(404, "not found")

    # ---- 配置写入
    def _apply_config(self, body):
        st = self.server.state
        with st._lock:
            return self._apply_config_locked(body)

    def _apply_config_locked(self, body):
        st = self.server.state
        candidate = dict(st.cfg)
        changed, restart = [], []
        for key, cast, lo, hi in (("interval", float, INTERVAL_MIN_S, INTERVAL_MAX_S),
                                  ("hist_len", int, 30, 3600),
                                  ("port", int, 1, 65535)):
            if key in body:
                val = _config_number(body[key], key, cast, lo, hi)
                if candidate.get(key) != val:
                    candidate[key] = val
                    changed.append(key)
                    if key == "port":
                        restart.append(key)
        if "bind" in body:
            b = str(body["bind"]).strip()
            if b in ("0.0.0.0", "127.0.0.1", "::"):
                if candidate.get("bind") != b:
                    candidate["bind"] = b
                    changed.append("bind")
                    restart.append("bind")
            else:
                raise ConfigError("bind 只允许 0.0.0.0 / 127.0.0.1")
        if "auth_mode" in body:
            m = str(body["auth_mode"]).strip()
            if m not in ("pairing", "lan"):
                raise ConfigError("auth_mode 只允许 pairing / lan")
            if candidate.get("auth_mode") != m:
                candidate["auth_mode"] = m
                changed.append("auth_mode")
        if "tls_enabled" in body:
            v = body["tls_enabled"]
            if not isinstance(v, bool):
                text = str(v).strip().lower()
                if text not in ("1", "true", "yes", "on", "0", "false", "no", "off"):
                    raise ConfigError("tls_enabled 取值非法")
                v = text in ("1", "true", "yes", "on")
            if bool(candidate.get("tls_enabled", True)) != v:
                candidate["tls_enabled"] = v
                changed.append("tls_enabled")
                restart.append("tls_enabled")     # 换/停 TLS 必须重新绑定监听套接字
        if changed:
            save_config(candidate)
            st.cfg.update(candidate)
            st.collector.interval = float(st.cfg["interval"])
            st.collector.set_hist_len(int(st.cfg["hist_len"]))   # 会顺手截断已有历史
            log("配置已更新：%s", ", ".join(changed))
        return changed, restart

    # ---- 诊断
    def _diagnostics(self):
        st = self.server.state
        out = {"ok": True, "checks": []}

        def add(name, status, detail):
            out["checks"].append({"name": name, "status": status, "detail": detail})

        sock = socket_path()
        add("网关 Socket", "ok" if os.path.exists(sock) else "error",
            "%s（%s）" % (sock, "存在" if os.path.exists(sock) else "不存在"))
        if st.socket_error:
            add("网关 Socket 绑定", "error", st.socket_error)
        if os.path.exists(sock):
            try:
                add("Socket 权限", "ok" if oct(os.stat(sock).st_mode & 0o777) == "0o600" else "warn",
                    oct(os.stat(sock).st_mode & 0o777))
            except OSError as exc:
                add("Socket 权限", "warn", str(exc))

        # 8799 是开发版采集器的端口：只报告，绝不触碰
        dev_busy = _port_busy("127.0.0.1", 8799)
        add("开发版端口 8799", "info",
            "被占用（开发版采集器在用，本应用不会改动它）" if dev_busy else "空闲")

        add("遥测端口", "ok" if _port_busy(st.cfg["bind"] if st.cfg["bind"] != "0.0.0.0" else "127.0.0.1",
                                          st.cfg["port"]) else "error",
            "%s:%s" % (st.cfg["bind"], st.cfg["port"]))
        add("鉴权模式", "warn" if st.cfg["auth_mode"] == "lan" else "ok",
            "内网免令牌（仅排障用）" if st.cfg["auth_mode"] == "lan" else "配对令牌")

        # TLS：打开着就必须是 ok；没打开而配置要求打开 = error，绝不静默降级
        tls = getattr(st, "tls", {}) or {}
        if tls.get("enabled"):
            add("遥测面 TLS", "ok", "%s，指纹 SHA256 %s，到期 %s"
                % (tls.get("subject") or "自签证书", tls.get("fingerprint"),
                   tls.get("not_after") or "未知"))
            add("首次取证书通道", "ok",
                "明文（只放行 /api/v1/identity，别的路径一律 403）：开发板在固定证书之前"
                "没法建 TLS，靠这一次明文连接把证书取回去，由用户在屏幕上比对指纹")
        elif tls.get("configured"):
            add("遥测面 TLS", "error", "%s（配置要求启用但当前是明文 HTTP）"
                % (tls.get("error") or "未知原因"))
        else:
            add("遥测面 TLS", "warn", "配置里已关闭（tls_enabled=false），当前为明文 HTTP")

        add("容器采集", "warn" if st.cfg["docker_enabled"] else "ok",
            "已开启，会读取 docker.sock" if st.cfg["docker_enabled"] else "已关闭（默认）")
        add("运行用户", "ok", "uid=%d" % os.getuid())
        return out

    # ---- 管理页
    def _admin_html(self):
        # fnOS 把 app.tgz 的内容直接解到 target（$TRIM_APPDEST）下，所以管理页
        # 在 $TRIM_APPDEST/ui/www/；开发机直接对着包目录跑时在 <包根>/app/ui/www/。
        # 两种布局都试，外加"和 server/ 同级"这一次兜底。
        here = os.path.dirname(os.path.abspath(__file__))
        for cand in (os.path.join(app_dest(), "ui", "www", "index.html"),
                     os.path.join(app_dest(), "app", "ui", "www", "index.html"),
                     os.path.join(os.path.dirname(here), "ui", "www", "index.html")):
            try:
                with open(cand, "r", encoding="utf-8") as f:
                    return f.read()
            except OSError:
                continue
        return ("<!doctype html><meta charset=utf-8><h1>飞牛监控</h1>"
                "<p>管理页文件缺失（ui/www/index.html）。服务本身运行中，"
                "遥测接口可用。</p>")


def _port_busy(host, port, timeout=1.0):
    """只做连接探测，绝不 bind 占位、绝不 kill 任何进程。"""
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return True
    except OSError:
        return False


# ---------------------------------------------------------------- 服务器

# accept 线程里的等待上界（审计 H12）。首字节给得很短：正常客户端 connect 之后
# 立刻就会把 ClientHello / 请求行写出去；握手给得宽一些，因为远端要算密码学。
TLS_PEEK_TIMEOUT_S = 3.0
TLS_HANDSHAKE_TIMEOUT_S = 10.0
HTTP_IDLE_TIMEOUT_S = 15.0
# cmd/main currently waits 40 * .25s before SIGKILL; share one drain deadline.
SHUTDOWN_DRAIN_BUDGET_S = 8.0


def _close_quietly(conn):
    try:
        conn.close()
    except OSError:
        pass


class ThreadedHTTPServer(socketserver.ThreadingMixIn, HTTPServer):
    daemon_threads = True
    allow_reuse_address = True
    request_queue_size = 64
    is_tls = False
    ssl_context = None
    # 整个连接生命周期上限，先占槽再创建线程，明文和Unix管理面也适用。
    # 保留probe_limit名称兼容已有检查；HTTP空闲超时不等于慢滴请求总时限。
    probe_limit = 32
    connection_timeout_s = 30.0
    drain_timeout_s = 10.0

    def __init__(self, *args, **kwargs):
        self._probe_slots = threading.BoundedSemaphore(self.probe_limit)
        self._connection_context = threading.local()
        self._requests_done = threading.Condition()
        self._requests = {}
        self._closing = False
        self._probe_rejected = 0
        self._probe_last_log = 0.0
        super().__init__(*args, **kwargs)

    def get_request(self):
        """只做 accept —— 首字节判定与 TLS 握手都挪到连接线程里（审计 H12）。

        为什么这里要多收一种明文连接：开发板首次连接时还不知道该信任哪张证书，
        没法建 TLS，而 ESP-IDF 的 esp-tls 在没有任何 CA 来源时会**直接拒绝连接**
        （"No server verification option set"，除非全局打开 ESP_TLS_INSECURE）。
        与其让板子全局放宽校验，不如让服务多收一种明文连接、只用来发证书，
        板子的 TLS 配置保持严格。分派依据是 TLS 记录头第一个字节 0x16。

        **为什么 probe 不在这里做（审计 H12）**：accept 线程一旦阻塞，堵住的是
        整个服务的入口。1.2.5 里 recv(1, MSG_PEEK)（默认无限等）和 wrap_socket
        （10 秒）都在这一层，于是几个"连上不说话"或"握手打一半"的客户端就能把
        accept 循环钉死：板子的遥测请求排在后面进不来，屏上数据停更，而服务日志
        里一个字都没有（表现为"NAS 那边好好的，板子就是不刷新"）。
        现在这一层只有 accept()，probe 在 process_request_thread（每连接一个线程）
        里做，各自有超时；创建线程前占槽，直到HTTP连接结束才释放。
        HTTP空闲超过HTTP_IDLE_TIMEOUT_S会关闭；这不是请求总时限。
        """
        conn, addr = self.socket.accept()
        try:
            conn.settimeout(None)
        except OSError:
            pass
        return conn, addr

    def process_request(self, request, client_address):
        # Reserve and register before spawning; close cannot miss an accepted worker.
        with self._requests_done:
            if self._closing:
                self.shutdown_request(request)
                return
            if not self._probe_slots.acquire(blocking=False):
                self._probe_rejected += 1
                now = time.monotonic()
                if now - self._probe_last_log >= 5.0:
                    self._probe_last_log = now
                    log("连接并发已达上限 %d，关闭连接（累计拒绝 %d）",
                        self.probe_limit, self._probe_rejected)
                self.shutdown_request(request)
                return
            self._requests[request] = request
            try:
                super().process_request(request, client_address)
            except Exception:
                # Interrupts may arrive after the worker starts: keep ownership
                # for worker/drain rather than releasing a live connection twice.
                del self._requests[request]
                self._probe_slots.release()
                self._requests_done.notify_all()
                self.shutdown_request(request)
                raise

    def process_request_thread(self, request, client_address):
        original = request
        timer = None

        def expire():
            # TLS wrapping detaches the raw fd. Resolve the registered live socket
            # under the same lock as wrap/publication and shutdown.
            with self._requests_done:
                live = self._requests.get(original)
                if live is not None:
                    try:
                        live.shutdown(socket.SHUT_RDWR)
                    except OSError:
                        pass

        try:
            # Absolute connection lifetime, including peek/handshake/HTTP; bytes
            # do not reset it. OS scheduling/backend waits are not hard realtime.
            self._connection_context.deadline = time.monotonic() + self.connection_timeout_s
            timer = threading.Timer(self.connection_timeout_s, expire)
            timer.daemon = True
            timer.start()
            if self.ssl_context is not None:
                request = self._tls_probe(request, client_address)
                if request is None:
                    return
            request.settimeout(HTTP_IDLE_TIMEOUT_S)
            self.finish_request(request, client_address)
        except Exception:
            self.handle_error(request, client_address)
        finally:
            try:
                if timer is not None:
                    timer.cancel()
                    if timer.ident is not None:
                        timer.join()
            finally:
                try:
                    with self._requests_done:
                        live = self._requests.get(original, request)
                    if live is not None:
                        self.shutdown_request(live)
                finally:
                    with self._requests_done:
                        self._requests.pop(original, None)
                        self._probe_slots.release()
                        self._requests_done.notify_all()

    def server_close(self):
        # Stop admission and interrupt socket reads, then wait for application writers.
        # A blocked filesystem/backend is not cancellable; report failed drain instead
        # of claiming a final flush while a daemon worker can still modify state.
        with self._requests_done:
            self._closing = True
            for request in self._requests.values():
                try:
                    request.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
        super().server_close()
        deadline = min(time.monotonic() + self.drain_timeout_s,
                       getattr(self, "shutdown_deadline", float("inf")))
        with self._requests_done:
            while self._requests:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError("请求线程未在停止预算内退出")
                self._requests_done.wait(remaining)

    def _tls_probe(self, conn, addr):
        """首字节 0x16 → 真握手；否则按明文放行。任何失败都自己关掉并返回 None。"""
        try:
            conn.settimeout(TLS_PEEK_TIMEOUT_S)
            head = conn.recv(1, socket.MSG_PEEK)
        except socket.timeout:
            _close_quietly(conn)
            log("连接 %s 在 %.1fs 内没有发出任何字节（扫描器或半开连接），已关闭",
                addr, TLS_PEEK_TIMEOUT_S)
            return None
        except OSError as exc:
            _close_quietly(conn)
            log("连接 %s 在首字节之前断开（%s），已关闭", addr, exc)
            return None
        if not head:
            _close_quietly(conn)          # EOF/RST：对端什么都没说就关了
            return None
        if head[:1] == b"\x16":
            try:
                conn.settimeout(TLS_HANDSHAKE_TIMEOUT_S)
                original = conn
                # Publish the SSLSocket before handshake detaches the raw fd from
                # the old object, so shutdown can interrupt a partial handshake.
                with self._requests_done:
                    if self._closing:
                        _close_quietly(conn)
                        return None
                    conn = self.ssl_context.wrap_socket(
                        conn, server_side=True, do_handshake_on_connect=False)
                    self._requests[original] = conn
                conn.do_handshake()
            except OSError as exc:
                _close_quietly(conn)
                log("连接 %s 的 TLS 握手失败（%s），已关闭", addr, exc)
                return None
        try:
            conn.settimeout(HTTP_IDLE_TIMEOUT_S)  # HTTP阶段仍有空闲上界
        except OSError:
            pass
        return conn

    def handle_error(self, request, client_address):
        # 握手/读写中途的 TLS 错误是正常的网络噪音（扫描器、明文探测），不该把
        # traceback 刷进服务日志——真正的处理异常照旧抛。
        if isinstance(sys.exc_info()[1], ssl.SSLError):
            return
        super().handle_error(request, client_address)


class UnixHTTPServer(ThreadedHTTPServer):
    """AF_UNIX 版：HTTPServer.server_bind 会对路径做 getfqdn，必须绕开。"""
    address_family = socket.AF_UNIX
    is_unix = True

    def server_bind(self):
        # Never take ownership of a pre-existing path, including a symlink.
        self._unix_identity = None
        socketserver.TCPServer.server_bind(self)
        info = os.lstat(self.server_address)
        if not stat.S_ISSOCK(info.st_mode):
            raise OSError("绑定后的路径不是Socket")
        self._unix_identity = (info.st_dev, info.st_ino)
        self.server_name = "nasscreencompanion"
        self.server_port = 0
        # Constructor failure calls server_close, including chmod/listen errors.
        os.chmod(self.server_address, 0o600)

    def server_activate(self):
        socketserver.TCPServer.server_activate(self)

    def _cleanup_unix_path(self):
        identity = getattr(self, "_unix_identity", None)
        if identity is None:
            return
        try:
            info = os.lstat(self.server_address)
        except FileNotFoundError:
            self._unix_identity = None
            return
        if not stat.S_ISSOCK(info.st_mode) or (info.st_dev, info.st_ino) != identity:
            # A later instance/file now owns the name; retain it on all exits.
            self._unix_identity = None
            return
        try:
            os.unlink(self.server_address)
        except FileNotFoundError:
            pass
        self._unix_identity = None

    def server_close(self):
        try:
            super().server_close()
        finally:
            self._cleanup_unix_path()


def make_servers(state, cfg, bind_socket=True):
    """两个面各自独立绑定。

    管理面 Socket 建不起来（target 目录不可写、路径过长……）时不能让整个进程
    死掉——遥测面是开发板要的东西，把它一起拖下水对用户没有任何好处。所以这里
    分别捕获，把失败原因交回给 run() 决定怎么报。
    """
    servers = []
    problems = []

    try:
        if bind_socket:
            try:
                srv = UnixHTTPServer(socket_path(), Handler)
                srv.state = state
                servers.append(srv)
            except OSError as exc:
                problems.append(("管理面 Unix Socket", socket_path(), exc))

        # TLS 只包遥测面：管理面走的是 Unix Socket，外面已经有飞牛的网关会话，
        # 再套一层 TLS 没有意义（网关到 Socket 是本机通信）。
        tls_info = {"configured": bool(cfg.get("tls_enabled", True)), "enabled": False,
                    "cert": tls_cert_path(), "key": tls_key_path(),
                    "fingerprint": None, "subject": None, "not_after": None,
                    "generated": False, "error": None}
        ssl_ctx = None
        if tls_info["configured"]:
            tls_info = prepare_tls()
            if tls_info["enabled"]:
                ssl_ctx, why = load_active_tls(tls_info)
                if ssl_ctx is None:
                    tls_info["enabled"] = False
                    tls_info["error"] = "加载证书失败：%s" % why
        state.tls = tls_info
        if tls_info["configured"] and ssl_ctx is None:
            problems.append(("遥测面 TCP", "%s:%s" % (cfg["bind"], cfg["port"]),
                             RuntimeError("TLS 已配置但不可用：%s" % (tls_info.get("error") or "证书不可用"))))
            return servers, problems

        try:
            tcp = ThreadedHTTPServer((cfg["bind"], int(cfg["port"])), Handler)
            tcp.state = state
            tcp.is_unix = False
            tcp.is_tls = bool(ssl_ctx)
            # 不在这里 wrap 监听套接字：改成每条连接在 get_request() 里按首字节
            # 分派，好让板子用一次明文 GET 取走证书（见 ThreadedHTTPServer）。
            tcp.ssl_context = ssl_ctx
            servers.append(tcp)
        except OSError as exc:
            problems.append(("遥测面 TCP", "%s:%s" % (cfg["bind"], cfg["port"]), exc))

        return servers, problems
    except BaseException:
        # Ownership has not yet been returned to run; unwind every bound listener.
        for srv in servers:
            try:
                srv.server_close()
            except Exception as exc:               # noqa: BLE001
                log("绑定失败后的监听器清理失败：%s", exc)
        raise


def run(cfg):
    state = State(cfg)
    servers, started_servers, threads = [], [], []
    cleanup_failed = False
    exit_code = 0
    previous_term = signal.getsignal(signal.SIGTERM)
    # Event-only handler also covers startup and cannot interrupt cleanup a second time.
    signal.signal(signal.SIGTERM, lambda *_: state.stop_requested.set())
    try:
        servers, problems = make_servers(state, cfg)
        if not any(not getattr(s, "is_unix", False) for s in servers):
            # 遥测端口起不来才是真正的致命错误：开发板什么也读不到
            detail = ""
            for what, where, exc in problems:
                if what == "遥测面 TCP":
                    detail = "%s（%s）" % (exc, where)
                    break
            if "Address already in use" in detail or (problems and
                                                      getattr(problems[-1][2], "errno", None) == errno.EADDRINUSE):
                msg = ("遥测端口 %s:%s 已被占用。为避免影响正在运行的服务，"
                       "本应用不会结束该进程。请改端口，或先确认占用者是谁。" % (cfg["bind"], cfg["port"]))
            else:
                msg = "遥测端口 %s:%s 无法监听：%s" % (cfg["bind"], cfg["port"], detail or "未知错误")
            log("启动失败：%s", msg)
            print(msg, file=sys.stderr)
            exit_code = 3
        else:
            log("启动：app=%s ver=%s proto=%d uid=%d", APPNAME, APPVER, PROTO_VERSION, os.getuid())
            state.socket_error = None
            for what, where, exc in problems:
                state.socket_error = "%s 绑定失败：%s（%s）" % (what, exc, where)
                log("警告：%s——管理页会打不开，遥测面不受影响", state.socket_error)
            if any(getattr(s, "is_unix", False) for s in servers):
                log("管理面 Socket：%s（0600，走飞牛统一网关）", socket_path())
            if state.tls.get("enabled"):
                log("遥测面 TLS：已启用（%s，指纹 SHA256 %s，到期 %s）",
                    state.tls.get("subject") or "自签证书", state.tls.get("fingerprint"),
                    state.tls.get("not_after") or "未知")
                log("首次取证书通道：同一个端口上另收明文连接，但只放行 /api/v1/identity"
                    "（开发板在固定证书之前建不了 TLS，靠它把证书取回去比对指纹）")
            elif state.tls.get("configured"):
                log("遥测面 TLS：未能启用（%s）——本次为明文 HTTP，配对令牌仍然必需。"
                    "管理页「诊断」里可以看到详情。", state.tls.get("error") or "未知原因")
            else:
                log("遥测面 TLS：配置里被关闭（tls_enabled=false）——明文 HTTP，仅限排障")
            log("遥测面 TCP：%s:%s（auth_mode=%s，docker=%s，tls=%s）",
                cfg["bind"], cfg["port"], cfg["auth_mode"], cfg["docker_enabled"],
                "on" if state.tls.get("enabled") else "off")

            if not state.stop_requested.is_set():
                state.collector.start()
            # 先绑定再等首帧：端口早一刻可用，板子不会连不上
            deadline = time.monotonic() + 5.0
            while time.monotonic() < deadline:
                with state.collector.lock:
                    ready = state.collector.snapshot.get("ready")
                if ready or state.stop_requested.wait(0.1):
                    break

            for srv in servers:
                if state.stop_requested.is_set():
                    break
                t = threading.Thread(target=srv.serve_forever, kwargs={"poll_interval": 0.5},
                                     name="http", daemon=True)
                t.start()
                threads.append(t)
                started_servers.append(srv)

            if not state.stop_requested.is_set():
                with state.collector.lock:
                    seq, ready = state.collector.snapshot.get("seq"), state.collector.snapshot.get("ready")
                log("就绪：seq=%s ready=%s", seq, ready)
            while not state.stop_requested.wait(0.5) and any(t.is_alive() for t in threads):
                pass
    except (KeyboardInterrupt, SystemExit):
        state.stop_requested.set()
        log("收到停止信号，正在停止")
    except Exception as exc:                       # noqa: BLE001
        exit_code = 1
        log("服务启动/运行失败：%s: %s", type(exc).__name__, exc)
    finally:
        shutdown_deadline = time.monotonic() + SHUTDOWN_DRAIN_BUDGET_S
        for srv in servers:
            srv.shutdown_deadline = shutdown_deadline
        # Stop every accept loop before waiting for either listener's workers.
        for srv in started_servers:
            try:
                srv.shutdown()
            except Exception as exc:               # noqa: BLE001
                cleanup_failed = True
                log("监听器停止失败：%s: %s", type(exc).__name__, exc)
        drained = True
        for srv in servers:
            try:
                srv.server_close()
            except Exception as exc:               # noqa: BLE001
                cleanup_failed = True
                drained = False
                log("监听器关闭/请求排空失败：%s: %s", type(exc).__name__, exc)
        try:
            state.collector.stop(timeout=max(0.0, shutdown_deadline - time.monotonic()))
        except Exception as exc:                   # noqa: BLE001
            cleanup_failed = True
            drained = False
            log("采集器停止失败：%s: %s", type(exc).__name__, exc)
        if drained:
            if not state.flush():
                cleanup_failed = True
        else:
            log("后台线程未排空，跳过最终落盘")
        log("停止收尾失败" if cleanup_failed else "已停止")
        signal.signal(signal.SIGTERM, previous_term)
    return 1 if cleanup_failed else exit_code


def selftest():
    cfg = load_config()
    print(json.dumps({"config": {k: v for k, v in cfg.items() if k not in ("devices", "_revision")},
                      "devices": len(cfg["devices"]),
                      "paths": {"appdest": app_dest(), "pkgvar": pkg_var(),
                                "socket": socket_path()}},
                     ensure_ascii=False, indent=2))
    coll = CompanionCollector(interval=cfg["interval"], hist_len=cfg["hist_len"],
                              docker_enabled=cfg["docker_enabled"])
    coll._cpu()
    coll._net()
    coll._disk_io()
    time.sleep(1.05)
    snap = coll.sample()
    print(json.dumps({"seq": snap["seq"], "caps": snap["caps"], "trunc": snap["trunc"],
                      "modules": snap["modules"]}, ensure_ascii=False, indent=2))
    return 0


def tls_status_cmd(regen=False):
    """--tls-status / --tls-regen：给生命周期脚本和运维看的一行结论。"""
    cfg = load_config()
    if not regen and not cfg.get("tls_enabled", True):
        print("TLS 已关闭（config.json 里 tls_enabled=false）——遥测面是明文 HTTP", file=sys.stderr)
        return 1
    info = prepare_tls(regen=regen)
    if info.get("enabled"):
        print("TLS 已启用｜%s｜指纹 SHA256 %s｜到期 %s"
              % (info.get("subject") or "自签证书", info.get("fingerprint"),
                 info.get("not_after") or "未知"))
        return 0
    print("TLS 未启用：%s" % (info.get("error") or "未知原因"), file=sys.stderr)
    return 1


def main(argv=None):
    ap = argparse.ArgumentParser(description="NAS 屏幕伴侣后端服务")
    ap.add_argument("--serve", action="store_true", help="启动服务（生命周期脚本用）")
    ap.add_argument("--selftest", action="store_true", help="自检后退出")
    ap.add_argument("--tls-status", action="store_true",
                    help="打印证书状态与指纹（缺证书时生成），未启用则退出码 1")
    ap.add_argument("--tls-regen", action="store_true",
                    help="重新生成自签证书（指纹会变，已配对的板子需要重新确认）")
    ap.add_argument("--check-port", type=int, metavar="PORT",
                    help="检测端口是否被占用（占用则退出码 1），不做任何改动")
    args = ap.parse_args(argv)

    if args.check_port is not None:
        if not 1 <= args.check_port <= 65535:
            ap.error("--check-port 必须在 1~65535 内")
        cfg = load_config()
        host = cfg["bind"] if cfg["bind"] != "0.0.0.0" else "127.0.0.1"
        if _port_busy(host, args.check_port):
            print("端口 %d 已被占用" % args.check_port, file=sys.stderr)
            return 1
        print("端口 %d 可用" % args.check_port)
        return 0
    if args.tls_regen:
        return tls_status_cmd(regen=True)
    if args.tls_status:
        return tls_status_cmd()
    if args.selftest:
        return selftest()
    return run(load_config())


def main_with_exit_receipt(argv=None):
    args = list(sys.argv[1:] if argv is None else argv)
    serving = not args or "--serve" in args
    result = 1
    try:
        result = main(args)
        return result
    except SystemExit as exc:
        result = exc.code if type(exc.code) is int else 1
        raise
    finally:
        if serving:
            target = os.path.join(os.path.dirname(cfg_path()), "service-exit.json")
            os.makedirs(os.path.dirname(target), exist_ok=True)
            fd, candidate = tempfile.mkstemp(prefix=".service-exit-", dir=os.path.dirname(target))
            try:
                with os.fdopen(fd, "w", encoding="utf-8") as stream:
                    fd = None
                    owner = os.environ.get("NSC_SERVICE_PID", "")
                    owner = int(owner) if owner.isdigit() and int(owner) > 0 else os.getpid()
                    json.dump({"pid": owner, "code": result}, stream)
                    stream.flush()
                    os.fsync(stream.fileno())
                os.replace(candidate, target)
            finally:
                if fd is not None:
                    os.close(fd)
                try:
                    os.unlink(candidate)
                except FileNotFoundError:
                    pass


if __name__ == "__main__":
    sys.exit(main_with_exit_receipt())
