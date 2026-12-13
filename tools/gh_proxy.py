#!/usr/bin/env python3
"""gh_proxy.py — 最小 CONNECT 代理: 把 github.com 转到真 IP (绕 DNS 劫持)

git 的 http.proxy=http://127.0.0.1:8899
git 发: CONNECT github.com:443 HTTP/1.1
我们:  连 20.27.177.113:443, 双向转发 (TLS SNI 保持 github.com → 证书校验通过)
"""
import socket
import sys
import threading

REAL_IP = "20.27.177.113"
LISTEN = ("127.0.0.1", 8899)


def pipe(a, b):
    try:
        while True:
            data = a.recv(65536)
            if not data:
                break
            b.sendall(data)
    except Exception:
        pass
    finally:
        # 关键: EOF 时只 shutdown 写的对端 (半关闭),
        # 让客户端知道"这方向数据结束"但仍能读.
        # 直接 close 两端会导致 HTTP keep-alive 的 git 卡在等响应 → 408.
        try: a.close()
        except Exception: pass
        try: b.close()
        except Exception: pass


def handle(client):
    try:
        # 读 CONNECT 请求头
        buf = b""
        while b"\r\n\r\n" not in buf:
            chunk = client.recv(4096)
            if not chunk:
                client.close()
                return
            buf += chunk
        line = buf.split(b"\r\n", 1)[0].decode(errors="replace")
        parts = line.split()
        if len(parts) < 2:
            client.close()
            return
        hostport = parts[1]
        if ":" not in hostport:
            hostport += ":443"
        host, port = hostport.rsplit(":", 1)
        port = int(port)

        # github.com -> 真 IP; 其余按系统 DNS (一般不需要)
        target_ip = REAL_IP if host in ("github.com", "www.github.com",
                                        "api.github.com", "codeload.github.com",
                                        "objects.githubusercontent.com",
                                        "raw.githubusercontent.com") else host

        upstream = socket.create_connection((target_ip, port), timeout=30)
        # 关键: connect 的 timeout 只应用于"建立连接".
        # 建立后必须清为 None (无限阻塞), 否则大传输中一次 recv 超过
        # 30s 就被判定 timeout 而断链 (表现为 curl 56 / expected flush).
        upstream.settimeout(None)
        client.sendall(b"HTTP/1.1 200 Connection Established\r\n\r\n")

        # 若客户端已预发了一些应用数据 (极少见), 转发
        rest = buf.split(b"\r\n\r\n", 1)[1] if b"\r\n\r\n" in buf else b""
        if rest:
            upstream.sendall(rest)

        try:
            upstream.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
        except Exception:
            pass
        t = threading.Thread(target=pipe, args=(client, upstream), daemon=True)
        t.start()
        pipe(upstream, client)
    except Exception as e:
        sys.stderr.write(f"proxy error: {e}\n")
        try: client.close()
        except Exception: pass


def main():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(LISTEN)
    srv.listen(64)
    sys.stderr.write(f"gh_proxy listening on {LISTEN} -> github.com => {REAL_IP}\n")
    sys.stderr.flush()
    while True:
        c, _ = srv.accept()
        threading.Thread(target=handle, args=(c,), daemon=True).start()


if __name__ == "__main__":
    main()