"""Draw the calibrated sequence selected by analyze.py."""

from html import escape
from pathlib import Path


def timeline(output, label, rows, example, audio, samples, media):
    seq, at, start, end, seen = example
    width, offset = 1060, 144
    lo = at - 9000
    hi = at + 27000

    def x(t):
        return offset + width * (t - lo) / (hi - lo)

    svg = [
        '<svg xmlns="http://www.w3.org/2000/svg" width="1240" height="402" viewBox="0 0 1240 402">',
        '<style>text { font: 14px sans-serif; fill: #253951 } .head {font-size:20px; font-weight:600}</style>',
        '<rect width="100%" height="100%" fill="#f7fafc"/>',
    ]

    def text(px, py, value, style=""):
        svg.append(f'<text x="{px:.2f}" y="{py}" {style}>{escape(str(value))}</text>')

    def line(t, y1, y2, color):
        svg.append(f'<path d="M{x(t):.2f} {y1}V{y2}" stroke="{color}" stroke-width="1.5"/>')

    text(22, 32, f"{label}    /    ME job {seq}    /    milliseconds from producer return", 'class="head"')
    for i in range(-9, 28, 3):
        t = at + i * 1000
        text(x(t), 63, i, 'text-anchor="middle"')
        line(t, 70, 309, "#c8d3df")
    for i, title in enumerate(("Allegrex", "ME graphics", "ME audio", "GE samples", "Display")):
        text(22, 97 + i * 48, title)

    def bar(a, b, lane, name, color):
        left, right = max(lo, a), min(hi, b)
        if left >= right:
            return
        y = 77 + lane * 48
        size = x(right) - x(left)
        svg.append(f'<rect x="{x(left):.2f}" y="{y}" width="{size:.2f}" height="28" fill="{color}">'
                   f'<title>{name} {a-at:+.0f} to {b-at:+.0f} µs</title></rect>')
        if size > 7 * len(name) + 10:
            text(x(left) + 6, y + 19, name, 'style="fill:white"')

    opened = {}
    periods = {"SIM_BEGIN": ("SIM_END", "Simulation", "#345c95"),
               "RENDER_BEGIN": ("FRONTEND_END", "Frontend", "#137772"),
               "GE_WAIT_BEGIN": ("GE_WAIT_END", "GE sync", "#b24927"),
               "ACQUIRE_BEGIN": ("ACQUIRE_END", "Acquire", "#876125")}
    for stamp, event, a, b, c, d, e in rows:
        key = event.name
        if key == "DISPATCH":
            kind = "Replay" if c else "Fresh"
        if key in periods:
            close, name, color = periods[key]
            opened[close] = (stamp, kind if name == "Frontend" else name, color)
        if key in opened:
            begin, name, color = opened.pop(key)
            bar(begin, stamp, 0, name, color)
        if lo < stamp < hi and key in ("VBLANK", "SWAP_END"):
            line(stamp, 263, 305, "#24324e" if key == "VBLANK" else "#a55223")
    for a, b, accepted in media:
        bar(a, b, 1, "Used" if accepted else "Discarded", "#754a9c" if accepted else "#b1a7be")
    for a, b in audio:
        bar(a, b, 2, "Synthesis", "#365788")
    for t, state in samples:
        if lo <= t <= hi:
            color = {2: "#137772", 3: "#b24927"}.get(state, "#96a4b9")
            svg.append(f'<circle cx="{x(t):.2f}" cy="235" r="4" fill="{color}"><title>State {state}</title></circle>')
    if not samples:
        text(offset, 241, "No sampler in this timing run")
    text(22, 333, f"ME start {start-at:+.0f} µs     finish {end-at:+.0f} µs     CPU observed {seen-at:+d} µs"
                  "     •     Display marks show swap return in brown and VBlank in navy")
    text(22, 358, "CPU bars include preemption and memory stalls. Red is GE sync. Gold is buffer acquisition."
                   " Blank intervals have no marked work.")
    text(22, 383, "Purple is consumed graphics work. Pale purple is discarded."
                   " GE dots show driver status only. Green is running, red stalled, grey other.")
    Path(output).write_text("\n".join(svg + ["</svg>\n"]))
