"""Reuse SDL's compiler checks with Xcode, performed against the same SDK by Ninja."""
import sys,re
for line in open(sys.argv[1]):
    match = re.fullmatch(r'((?:HAVE|COMPILER|LINKER|LIBC)_[A-Z0-9_]+):INTERNAL=([01]?)\n', line)
    if match:
        print(f'set({match[1]} "{match[2]}" CACHE INTERNAL "SDK probe")')
