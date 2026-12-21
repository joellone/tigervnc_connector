#!/usr/bin/env python3
"""Minimal RFB 3.8 server for testing password auth. Fixed password 'testpass'.
Sends all-black raw framebuffer updates (zeros are valid in any pixel format)."""

import socket, struct, sys, threading

IP = 127, 0, 0, 1
PORT = 15900
PASSWORD = b"testpass"

# ---------------- DES (via pycryptodome) ----------------
from Crypto.Cipher import DES

def des_encrypt_block(key8, data8):
    return DES.new(key8, DES.MODE_ECB).encrypt(data8)

def rev8(bs):
    return bytes(int(f"{b:08b}"[::-1], 2) for b in bs)

# d3des (used by TigerVNC) applies the key schedule to bit-reversed key
# bytes, so to emulate it with a standard DES library we reverse the key
# bytes first. The VNC auth handshake additionally reverses the password
# key bytes itself, which cancels that reversal out.
OBFUSCATION_KEY = rev8(bytes([23, 82, 107, 6, 35, 78, 88, 7]))

def bitrev8(b):
    return int(f"{b:08b}"[::-1], 2)

# self-test with the classic DES vector
assert des_encrypt_block(bytes.fromhex("133457799BBCDFF1"), bytes.fromhex("0123456789ABCDEF")) == bytes.fromhex("85E813540F0AB405"), "DES self-test failed!"
print("DES self-test OK", flush=True)

def vnc_auth_response(challenge16, password):
    key = rev8((password + b"\0" * 8)[:8])
    return des_encrypt_block(key, challenge16[:8]) + des_encrypt_block(key, challenge16[8:])

def obfuscate(data8):
    return des_encrypt_block(OBFUSCATION_KEY, data8)

# ---------------- RFB server ----------------
W, H = 640, 480
LOG = lambda *a: print("[server]", *a, flush=True)

def recvn(conn, n):
    buf = b""
    while len(buf) < n:
        chunk = conn.recv(n - len(buf))
        if not chunk:
            return None
        buf += chunk
    return buf

def handle(conn):
    conn.sendall(b"RFB 003.008\n")
    if recvn(conn, 12) is None: return
    conn.sendall(bytes([1, 2]))  # one security type: VNCAuth(2)
    if recvn(conn, 1) != b"\x02": LOG("client did not pick VNCAuth"); return
    challenge = bytes(range(16))
    conn.sendall(challenge)
    resp = recvn(conn, 16)
    if resp is None: return
    if resp == vnc_auth_response(challenge, PASSWORD):
        conn.sendall(struct.pack(">I", 0))
        LOG("AUTH OK")
    else:
        conn.sendall(struct.pack(">I", 1) + struct.pack(">I", 12) + b"bad password")
        LOG("AUTH FAILED")
        return
    if recvn(conn, 1) is None: return  # ClientInit (shared)
    name = b"pwtest"
    pf = struct.pack(">BBBBHHHBBBxxx", 32, 24, 0, 1, 255, 255, 255, 16, 8, 0)
    conn.sendall(struct.pack(">HH", W, H) + pf + struct.pack(">I", len(name)) + name)
    LOG("ServerInit sent")
    pixfmt = {"bpp": 32, "truecolor": 1}
    while True:
        hdr = recvn(conn, 1)
        if hdr is None: LOG("client closed"); return
        m = hdr[0]
        if m == 0:  # SetPixelFormat
            body = recvn(conn, 19)
            if body is None: return
            bpp, depth, bigend, truecol = body[0], body[1], body[2], body[3]
            pixfmt = {"bpp": bpp, "truecolor": truecol}
            LOG("SetPixelFormat bpp=%d truecolor=%d", bpp, truecol)
            if not truecol and bpp == 8:
                cmap = struct.pack(">BxxH", 0, 0) + struct.pack(">H", 256)
                cmap += b"\0\0\0" * 256
                conn.sendall(cmap)
        elif m == 2:  # SetEncodings
            body = recvn(conn, 3)
            if body is None: return
            n = struct.unpack(">H", body[1:3])[0]
            encs = struct.unpack(">" + "i" * n, recvn(conn, 4 * n) or b"")
            LOG("SetEncodings n=%d", n)
        elif m == 3:  # FramebufferUpdateRequest
            body = recvn(conn, 9)
            if body is None: return
            bpp = pixfmt["bpp"]
            nbytes = W * H * (bpp // 8)
            upd = struct.pack(">BxH", 0, 1)
            upd += struct.pack(">HHHHi", 0, 0, W, H, 0)
            upd += b"\0" * nbytes
            conn.sendall(upd)
            LOG("FBU sent (%d bytes pixels)", nbytes)
        elif m == 4:
            if recvn(conn, 7) is None: return
        elif m == 5:
            if recvn(conn, 5) is None: return
        elif m == 150:  # EnableContinuousUpdates
            if recvn(conn, 9) is None: return
            LOG("ContinuousUpdates")
        else:
            LOG("unknown msg type %d", m)
            return

def main():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", PORT))
    srv.listen(5)
    LOG("listening on 127.0.0.1:%d password=%r", PORT, PASSWORD)
    end = threading.Timer(90, lambda: (LOG("timeout exit"), os._exit(0)))
    import os
    end.start()
    while True:
        conn, _ = srv.accept()
        LOG("client connected")
        try:
            handle(conn)
        except Exception as e:
            LOG("error: %r", e)
        finally:
            conn.close()

if __name__ == "__main__":
    main()
