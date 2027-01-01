import argparse
import re
from pathlib import Path


EDITS = {
    2110: ("Z or R", "{L} or {R}"),
    2118: ("press the C{DOWN} {CDN}\nButton", "press {SQUARE}"),
    4030: ("Z and R", "{L} and {R}"),
    20235: ("C{LEFT} {CLF}", "{TRIANGLE}"),
    20236: ("{DOWN} and C{LEFT} {CLF}", "pull back and\npress {TRIANGLE}"),
    20237: ("{DOWN} and C{DOWN} {CDN}", "pull back and\npress {SQUARE}"),
    20238: ("B Button", "{CIRCLE}"),
    20239: ("C{LEFT} {CLF}", "{TRIANGLE}"),
    20269: ("C{RIGHT} {CRT}", "{DPAD_RIGHT}"),
    20283: ("hold A", "hold {CROSS}"),
    20284: ("Hold A", "Hold {CROSS}"),
    20285: ("press R", "press {R}"),
    20286: ("C{LEFT} {CLF}", "{TRIANGLE}"),
    20287: ("Press {DOWN} and C{LEFT} {CLF} \nto do a somersault.", "Pull back and press\n{TRIANGLE} to somersault."),
    20288: ("For a U-turn, \npress {DOWN} and C{DOWN} {CDN}.", "For a U-turn, pull\nback and press {SQUARE}."),
    20289: ("Press B", "Press {CIRCLE}"),
    20290: ("press Z or R twice", "tap {L} or {R} twice"),
    20291: ("C{DOWN} {CDN}", "{SQUARE}"),
    20292: ("Z and R", "{L} and {R}"),
    20313: ("Hold A", "Hold {CROSS}"),
    23000: ("Control \nStick", "analog\nstick"),
    23002: ("Z or R", "{L} or {R}"),
    23003: ("Z or R", "{L} or {R}"),
    23004: ("Press B", "Press {CIRCLE}"),
    23005: ("hold A", "hold {CROSS}"),
    23015: ("C{LEFT} {CLF}", "{TRIANGLE}"),
    23016: ("C{DOWN} {CDN}", "{SQUARE}"),
    23017: ("To somersault,\npress {DOWN} and C{LEFT} {CLF}.", "To somersault, pull\nback and press {TRIANGLE}."),
    23019: ("Press {DOWN} and C{DOWN} {CDN}\nto U-turn.", "Pull back and press\n{SQUARE} to U-turn."),
    23021: ("C{UP} {CUP}", "{DPAD_UP}"),
    23022: ("C{RIGHT} {CRT}", "{DPAD_RIGHT}"),
    23023: ("Press A", "Press {CROSS}"),
}

CHARACTERS = {
    " ": "SPC", "\n": "NWL", "(": "LPR", ")": "RPR", ",": "CMA", ".": "PRD", "-": "DSH",
    "{UP}": "AUP", "{LEFT}": "ALF", "{DOWN}": "ADN", "{RIGHT}": "ART",
    "{CLF}": "CLF", "{CUP}": "CUP", "{CRT}": "CRT", "{CDN}": "CDN",
}
PROMPTS = {f"{{{button}}}": f"PSP_BUTTON_PROMPT_MSG_BASE + PSP_BUTTON_PROMPT_{button}"
           for button in ("CROSS", "CIRCLE", "SQUARE", "TRIANGLE", "L", "R", "DPAD_UP", "DPAD_RIGHT")}
MESSAGE = re.compile(r"(u16 gMsg_ID_(\d+)\[\] = \{)([^}]*)(\};)")
N64_GLYPHS = {"CLF", "CUP", "CRT", "CDN"}


def encode(text):
    tokens = []
    for character in re.findall(r"\{[A-Z_]+\}|.", text, re.DOTALL):
        if character in CHARACTERS:
            tokens.append(CHARACTERS[character])
        elif character in PROMPTS:
            tokens.append(PROMPTS[character])
        elif len(character) == 1 and character.isascii() and character.isalnum():
            tokens.append("_" + character)
        else:
            raise ValueError(f"unsupported radio character {character!r}")
    return tokens


def apply_edits(source):
    edited = set()

    def replace(match):
        message_id = int(match[2])
        tokens = [token.strip() for token in match[3].split(",") if token.strip()]
        if message_id not in EDITS:
            if N64_GLYPHS.intersection(tokens):
                raise ValueError(f"radio message {message_id} still contains an N64 button glyph")
            return match[0]

        before, after = map(encode, EDITS[message_id])
        positions = [index for index in range(len(tokens)) if tokens[index:index + len(before)] == before]
        if len(positions) != 1 or message_id in edited:
            raise ValueError(f"radio message {message_id} did not match exactly once")
        index = positions[0]
        tokens[index:index + len(before)] = after

        if (len(tokens) > 61 or tokens.count("NWL") > 3 or tokens[-2:] != ["NWL", "END"] or
                N64_GLYPHS.intersection(tokens)):
            raise ValueError(f"invalid PSP radio message {message_id}")
        lines = []
        line = []
        for token in tokens:
            line.append(token)
            if token in ("NWL", "END"):
                content = line[:-1]
                while content and content[-1] == "SPC":
                    content.pop()
                cells = sum(2 if char in PROMPTS.values() else 1 for char in content if not char.startswith("PRI"))
                if cells > 20:
                    raise ValueError(f"radio message {message_id} exceeds its text box")
                lines.append("    " + ", ".join(line) + ",\n")
                line = []
        edited.add(message_id)
        return match[1] + "\n" + "".join(lines) + match[4]

    result = MESSAGE.sub(replace, source)
    if edited != EDITS.keys():
        raise ValueError(f"missing radio messages: {sorted(EDITS.keys() - edited)}")
    return '#include "src/psp/button_prompts.h"\n' + result


def main():
    parser = argparse.ArgumentParser(description="Apply PSP control prompts to extracted US radio dialogue")
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        result = apply_edits(args.source.read_text())
    except ValueError as error:
        parser.error(str(error))
    args.output.write_text(result)


if __name__ == "__main__":
    main()
