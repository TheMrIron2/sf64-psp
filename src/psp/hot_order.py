"""Keep busy functions together in the link script after the fixed layout plan"""

from pathlib import Path
import sys

script, order = map(Path, sys.argv[1:])
rest = "    *(.text .stub .text.* .gnu.linkonce.t.*)\n"
lines = []
for name in order.read_text().split("\n"):
    if not name:
        lines.append("    . = ALIGN(64);")
    elif name.startswith("*"):
        lines.append(f"    {name}(.text .text.*)")
    elif not name.startswith("#"):
        # the compiler renames the copies it specialises
        copies = " ".join(f".text.{name}{end}" for end in ("", ".constprop.*", ".isra.*", ".part.*"))
        lines.append(f"    *({copies})")
text = script.read_text()
assert text.count(rest) == 1
script.write_text(text.replace(rest, "\n".join(lines) + "\n" + rest))
