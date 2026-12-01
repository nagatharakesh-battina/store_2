#!/usr/bin/env python3
"""Simple interactive client: type commands, see the server's replies.
Usage: python3 client.py [host] [port]      (open it in several terminals = several users)"""
import socket, sys

host = sys.argv[1] if len(sys.argv) > 1 else "127.0.0.1"
port = int(sys.argv[2]) if len(sys.argv) > 2 else 8080

sock = socket.create_connection((host, port))
f = sock.makefile("r")

def show_reply():
    while True:
        line = f.readline()
        if not line:
            print("[connection closed]"); sys.exit(0)
        if line.strip() == "END":
            return
        print(line, end="")

show_reply()                                   # welcome message
while True:
    try:
        cmd = input("> ")
    except (EOFError, KeyboardInterrupt):
        break
    sock.sendall((cmd + "\n").encode())
    show_reply()
    if cmd.strip().upper() == "QUIT":
        break
