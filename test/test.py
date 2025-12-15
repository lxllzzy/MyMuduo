#!/usr/bin/env python3
import socket, sys, time

HOST = '127.0.0.1'
PORT = 7777
MAX  = 2000          # 远大于 1023

socks = []
for i in range(MAX):
    try:
        s = socket.socket()
        s.connect((HOST, PORT))
        socks.append(s)
        print(f'\rconnected: {i+1}', end='', flush=True)
    except Exception as e:
        print(f'\nfailed at {i+1} : {e}')
        break

print(f'\nhold {len(socks)} connections, press Enter to release all')
input()
for s in socks:
    s.close()