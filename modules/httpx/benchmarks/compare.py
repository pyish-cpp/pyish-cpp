#!/usr/bin/env python3
"""Runs httpx_benchmarks (pyish) and python_httpx.py against one bench_server.
Usage: compare.py <bench_server> <httpx_benchmarks> [python with httpx]"""
import os
import resource
import subprocess
import sys

# A hundred connections at a time, on both sides: lift the open-file limit (256 on macOS).
soft, hard = resource.getrlimit(resource.RLIMIT_NOFILE)
resource.setrlimit(resource.RLIMIT_NOFILE, (min(hard, 10240), hard))

here = os.path.dirname(os.path.abspath(__file__))
server = subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
base = f"http://127.0.0.1:{int(server.stdout.readline())}"
python = sys.argv[3] if len(sys.argv) > 3 else sys.executable
subprocess.run([sys.argv[2], base], check=True)
print()
subprocess.run([python, os.path.join(here, "python_httpx.py"), base], check=True)
server.stdin.close()
server.wait()
