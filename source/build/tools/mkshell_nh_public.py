#!/usr/bin/env python3
"""LUAp0rt 1.0 portable build: runs post_rc1/tools/mkshell_nh.py UNCHANGED (its own code, checks and pinned native routine),
with one difference: the two F1/F2 edit scripts it reads are this archive's copies. They differ from the sealed scripts
only in a docstring (the PS5's LAN address, replaced by <LAN-address>); mkshell_nh.py pins them by SHA-256, so the pins
used here are the copies' own (each still an exact-bytes pin). The edits it takes from them were proven identical when
this build was generated (portable_build_v1_0.py). Usage: mkshell_nh_public.py <tools root> <in.lua> <out.lua>"""
import importlib.util, os, sys
sys.dont_write_bytecode = True
root, src, dst = sys.argv[1:4]
sp = importlib.util.spec_from_file_location("mkshell_nh", os.path.join(root, "experimental", "post_rc1", "tools", "mkshell_nh.py"))
m = importlib.util.module_from_spec(sp); sp.loader.exec_module(m)
m.F1S = (m.F1S[0], "fc81621e7b53ea3618bdae6b62fdfec4f758e9487b1c0718c5d57854c525997a")
m.f2_script_pin = lambda: "34a21d4366cc5733d8c9e7f5d40f12815cfab789c0bce8fa0012e4d0268e9eb9"
sys.argv = ["mkshell_nh.py", src, dst]
sys.exit(m.main())
