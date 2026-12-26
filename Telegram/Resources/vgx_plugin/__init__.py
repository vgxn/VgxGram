# VgxGram plugin host package.
# This package is shipped inside the embedded runtime (proxy_runtime.zip)
# and runs as a sidecar process: python.exe -m vgx_plugin.
from .host import main

__all__ = ['main']
