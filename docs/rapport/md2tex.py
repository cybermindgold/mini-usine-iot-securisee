"""Convertit feuille_de_route.md (export du document) en feuille_de_route.tex.

Usage : python md2tex.py
Puis :  lualatex feuille_de_route.tex   (deux fois, pour la table des matières)
"""
import re
from pathlib import Path

HERE = Path(__file__).parent
SRC = HERE / "feuille_de_route.md"
DST = HERE / "body.tex"

SPECIALS = {
    "\\": r"\textbackslash{}", "{": r"\{", "}": r"\}", "$": r"\$", "&": r"\&",
    "#": r"\#", "^": r"\^{}", "_": r"\_", "%": r"\%", "~": r"\textasciitilde{}",
}


def esc(text):
    return "".join(SPECIALS.get(c, c) for c in text)


def esc_code(text):
    out = []
    for k, c in enumerate(text):
        if c.isupper() and k and text[k - 1].islower():
            out.append(r"\allowbreak{}")  # coupure possible dans vTaskNotifyGiveFromISR
        out.append(SPECIALS.get(c, c))
        if c in "/_.=,:|\\-":
            out.append(r"\allowbreak{}")
    return "".join(out)


INLINE = re.compile(
    r"(?P<code>`[^`]+`)"
    r"|(?P<bold>\*\*.+?\*\*)"
    r"|(?P<link>\[[^\]]+\]\([^)\s]+\))"
    r"|(?P<url>https?://[^\s)<>`]+)"
    r"|(?P<ital>\*[^*\s][^*]*?\*)"
)


def inline(s):
    out, pos = [], 0
    for m in INLINE.finditer(s):
        out.append(esc(s[pos:m.start()]))
        kind, tok = m.lastgroup, m.group()
        if kind == "code":
            out.append(r"\code{" + esc_code(tok[1:-1]) + "}")
        elif kind == "bold":
            out.append(r"\textbf{" + inline(tok[2:-2]) + "}")
        elif kind == "ital":
            out.append(r"\emph{" + inline(tok[1:-1]) + "}")
        elif kind == "link":
            text, url = re.match(r"\[([^\]]+)\]\(([^)]+)\)", tok).groups()
            out.append(r"\href{" + url.replace("%", r"\%").replace("#", r"\#") + "}{" + inline(text) + "}")
        elif kind == "url":
            trail = ""
            while tok and tok[-1] in ".,;:":
                trail, tok = tok[-1] + trail, tok[:-1]
            out.append(r"\url{" + tok + "}" + esc(trail))
        pos = m.end()
    out.append(esc(s[pos:]))
    return "".join(out)


def plain(s):
    return esc(re.sub(r"[`*]", "", s))


def split_row(line):
    s = line.strip()
    if s.startswith("|"):
        s = s[1:]
    if s.endswith("|"):
        s = s[:-1]
    cells, cur, in_code = [], [], False
    for c in s:
        if c == "`":
            in_code = not in_code
        if c == "|" and not in_code:
            cells.append("".join(cur).strip())
            cur = []
        else:
            cur.append(c)
    cells.append("".join(cur).strip())
    return cells


def table(lines):
    rows = [split_row(l) for l in lines]
    head, body = rows[0], rows[2:]
    n = len(head)
    lens = []
    for j in range(n):
        col = [len(re.sub(r"[`*]", "", r[j])) for r in rows[:1] + body if j < len(r)]
        lens.append(max(4.0, sum(col) / len(col)) ** 0.85)
    tot = sum(lens)
    f = [max(0.55, n * l / tot) for l in lens]
    k = n / sum(f)
    f = [x * k for x in f]
    spec = "|" + "|".join(
        r">{\raggedright\arraybackslash\hsize=%.3f\hsize\linewidth=\hsize}X" % x for x in f
    ) + "|"
    hdr = " & ".join(r"\textbf{" + inline(c) + "}" for c in head) + r" \\ \hline"
    out = [
        r"\begin{tablo}{" + spec + "}",
        r"\hline", hdr, r"\endfirsthead",
        r"\hline", hdr, r"\endhead",
    ]
    for r in body:
        r = (r + [""] * n)[:n]
        out.append(" & ".join(inline(c) for c in r) + r" \\ \hline")
    out += [r"\end{tablo}"]
    return "\n".join(out)


def heading(level, text):
    tex = inline(text)
    if level == 2:  # section numérotée, comme dans les rapports
        return r"\section[\texorpdfstring{%s}{%s}]{%s}" % (tex, plain(text), tex)
    return (r"\Needspace{6\baselineskip}\subsection*{%s}" % tex + "\n"
            + r"\addcontentsline{toc}{subsection}{\texorpdfstring{%s}{%s}}" % (tex, plain(text)))


def convert(md):
    lines = md.splitlines()
    out, i = [], 0
    while i < len(lines):
        line = lines[i]
        s = line.strip()
        if s.startswith("```"):
            j = i + 1
            while not lines[j].strip().startswith("```"):
                j += 1
            out.append(r"\begin{codebox}" + "\n" + r"\begin{Verbatim}")
            out.extend(lines[i + 1:j])
            out.append(r"\end{Verbatim}" + "\n" + r"\end{codebox}")
            i = j + 1
            continue
        if not s:
            out.append("")
            i += 1
            continue
        if s.startswith("# ") or s.startswith("Dec 6, 2026"):
            i += 1  # titre et date : repris dans la page de titre
            continue
        if "embedded content" in s:
            fig = "fig_planning" if "planning" in s else "fig_architecture"
            out.append(r"\input{%s}" % fig)
            i += 1
            continue
        if s.startswith("### "):
            out.append(heading(3, s[4:]))
            i += 1
            continue
        if s.startswith("## "):
            out.append((r"\clearpage" + "\n" if s[3:].startswith(("Lot", "Méthode", "Sources")) else "")
                       + heading(2, s[3:]))
            i += 1
            continue
        if s.startswith("|"):
            j = i
            while j < len(lines) and lines[j].strip().startswith("|"):
                j += 1
            out.append(table(lines[i:j]))
            i = j
            continue
        m = re.match(r"(- |\d+\. )", s)
        if m:
            env = "itemize" if s.startswith("- ") else "enumerate"
            out.append(r"\begin{%s}" % env)
            while i < len(lines) and re.match(r"(- |\d+\. )", lines[i].strip()):
                item = re.sub(r"^(- |\d+\. )", "", lines[i].strip())
                out.append(r"\item " + inline(item))
                i += 1
            out.append(r"\end{%s}" % env)
            continue
        para = []
        while i < len(lines):
            t = lines[i].strip()
            if not t or t.startswith(("```", "#", "|", "- ")) or re.match(r"\d+\. ", t):
                break
            para.append(t)
            i += 1
        out.append(inline(" ".join(para)))
    return "\n".join(out) + "\n"


if __name__ == "__main__":
    DST.write_text(convert(SRC.read_text(encoding="utf-8")), encoding="utf-8")
    print("écrit :", DST)
