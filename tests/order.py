#!/usr/bin/env python3
"""Orders a put-away of virtax_host directly, as the worker does from its configuration.

usage: order.py FILE KEEP         put memory over KEEP away in FILE: 220 (MiB) or 1p (pages)
       order.py none              no limit, and no file once it is empty
       order.py held              what the module holds
"""
import importlib.machinery
import importlib.util
import os
import sys

loader = importlib.machinery.SourceFileLoader("releve", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "releve"))
releve = importlib.util.module_from_spec(importlib.util.spec_from_loader("releve", loader))
loader.exec_module(releve)

if __name__ == "__main__":
    module = releve.Module()
    if sys.argv[1] == "none":
        print("answer", module.order_put_away("", releve.NO_LIMIT))
    elif sys.argv[1] != "held":
        pages = int(sys.argv[2][:-1]) if sys.argv[2].endswith("p") else int(float(sys.argv[2]) * 256)
        print("answer", module.order_put_away(sys.argv[1], pages))
    print({k: (v >> 20 if k in ("in_memory", "put_away", "room") else v) for k, v in module.held().items()})
