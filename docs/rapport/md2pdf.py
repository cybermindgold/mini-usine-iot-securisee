"""Produit les PDF du rapport a partir des sources Markdown, dans le style du rapport TechCorp
(page de garde ENSA Tetouan, bandeau bleu, en-tetes de page, tableaux a filets, legendes).
Dossier autonome : sources, images, schema et convertisseur sont tous dans docs/rapport/.

Usage : python md2pdf.py            -> rapport_complet.pdf et rapport_synthese.pdf
        python md2pdf.py synthese   -> un seul
Compilation : lualatex, trois passes.

Syntaxe en plus du Markdown simple (md2tex.py) :
  ## / ### / ####          section, sous-section, titre de paragraphe ; ## *Titre : non numerote
  Tableau : legende        juste apres un tableau
  ![legende](images/x.png 70)   figure ; fichier absent -> cadre « Capture à insérer »
  ```c Legende             extrait de code numerote (c, python, js, sh)
  > **Titre** puis > texte encadre a titre ; > texte : encadre gris
  <!-- fig:architecture --> schema TikZ ; <!-- clearpage --> saut de page
"""
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).parent
sys.path.insert(0, str(HERE))
import md2tex  # noqa: E402

DOCS = {
    "complet": dict(titre="RAPPORT DE PROJET", src=["complet/1_introduction.md", "complet/2_materiel.md", "complet/3_surete.md", "complet/4_reseau_cyber.md", "complet/5_ia.md", "complet/6_bilan.md"], bandeau="Rapport de projet", toc=True,
                    version="Version complète"),
    "synthese": dict(titre="RAPPORT DE PROJET", src="rapport_synthese.md", bandeau="Rapport de projet", toc=False,
                     version="Synthèse"),
}
LANG = {"c": "C", "python": "Python", "js": "Java", "sh": "bash"}
inline, esc = md2tex.inline, md2tex.esc


def heading(level, text):
    star = text.startswith("*")
    text = text.lstrip("*").strip()
    tex, pl = inline(text), md2tex.plain(text)
    cmd = {2: "section", 3: "subsection", 4: "paragraph"}[level]
    if star:
        out = r"\%s*{%s}" % (cmd, tex)
        if level == 2:
            out += "\n" + r"\addcontentsline{toc}{section}{\texorpdfstring{%s}{%s}}" % (tex, pl)
        return r"\Needspace{8\baselineskip}" + out
    return r"\Needspace{8\baselineskip}\%s[\texorpdfstring{%s}{%s}]{%s}" % (cmd, tex, pl, tex)


def table(lines, caption=None):
    rows = [md2tex.split_row(l) for l in lines]
    head, body = rows[0], rows[2:]
    n = len(head)
    lens = []
    for j in range(n):
        col = [len(re.sub(r"[`*]", "", r[j])) for r in rows[:1] + body if j < len(r)]
        lens.append(max(4.0, sum(col) / len(col)) ** 0.85)
    f = [max(0.55, n * x / sum(lens)) for x in lens]
    f = [x * n / sum(f) for x in f]
    spec = "|" + "|".join(r">{\raggedright\arraybackslash\hsize=%.3f\hsize\linewidth=\hsize}X" % x for x in f) + "|"
    hdr = " & ".join(r"\textbf{" + inline(c) + "}" for c in head) + r" \\ \hline"
    out = [r"\begin{tablo}{" + spec + "}", r"\hline", hdr, r"\endfirsthead",
           r"\hline", hdr, r"\endhead"]
    for r in body:
        r = (r + [""] * n)[:n]
        out.append(" & ".join(inline(c) for c in r) + r" \\ \hline")
    out.append(r"\end{tablo}")
    if caption:                           # legende centree sous le tableau
        out.append(r"\vspace{-0.4em}\captionof{table}{%s}\vspace{0.4em}" % inline(caption))
    return "\n".join(out)


def figure(cap, path, width):
    w = int(width) / 100
    capt = r"\caption{%s}" % inline(cap) if cap else ""
    if (HERE / path).exists():
        body = r"\includegraphics[width=%.2f\linewidth,height=0.42\textheight,keepaspectratio]{%s}" % (w, path)
    else:
        body = (r"\fcolorbox{black!40}{lgray}{\parbox[c][3.4cm][c]{%.2f\linewidth}{\centering"
                r"\color{black!60}\itshape Capture à insérer\\[0.3em]\small\texttt{%s}}}" % (w, esc(path)))
    return r"\begin{figure}[H]\centering" + body + capt + r"\end{figure}"


def code(lang, cap, lines):
    opts = ["language=" + LANG[lang]] if lang in LANG else []
    if cap:
        opts.append("caption={%s}" % esc(cap))
    return "\\begin{lstlisting}[%s]\n%s\n\\end{lstlisting}" % (",".join(opts), "\n".join(lines))


def convert(md):
    lines = md.splitlines()
    out, buf, i = [], [], 0

    def flush():
        if buf:
            out.append(md2tex.convert("\n".join(buf)))
            buf.clear()

    while i < len(lines):
        raw = lines[i]
        s = raw.strip()
        if s.startswith("# "):
            i += 1
            continue
        m = re.match(r"(#{2,4}) (.+)", s)
        if m:
            flush()
            out.append(heading(len(m.group(1)), m.group(2)))
            i += 1
            continue
        if s.startswith("```"):
            flush()
            m = re.match(r"```(\w*)\s*(.*)", s)
            j = i + 1
            while not lines[j].strip().startswith("```"):
                j += 1
            out.append(code(m.group(1), m.group(2), lines[i + 1:j]))
            i = j + 1
            continue
        if s.startswith("|"):
            flush()
            j = i
            while j < len(lines) and lines[j].strip().startswith("|"):
                j += 1
            rows_end, cap = j, None
            if j < len(lines) and lines[j].strip().startswith("Tableau :"):
                cap = lines[j].strip()[len("Tableau :"):].strip()
                j += 1
            out.append(table(lines[i:rows_end], cap))
            i = j
            continue
        m = re.match(r"!\[(.*)\]\((\S+?)(?:\s+(\d+))?\)$", s)
        if m:
            flush()
            out.append(figure(m.group(1), m.group(2), m.group(3) or "80"))
            i += 1
            continue
        if s in ("<!-- fig:architecture -->", "<!-- clearpage -->"):
            flush()
            out.append(r"\input{fig_architecture}" if "architecture" in s else r"\clearpage")
            i += 1
            continue
        if s.startswith(">"):
            flush()
            box = []
            while i < len(lines) and lines[i].strip().startswith(">"):
                box.append(lines[i].strip()[1:].strip())
                i += 1
            t = re.fullmatch(r"\*\*(.+)\*\*", box[0]) if box else None
            if t and len(box) > 1:
                out.append(r"\begin{tcolorbox}[enhanced,breakable,colback=lgray,colframe=tblue,"
                           r"coltitle=white,fonttitle=\bfseries,title={%s},arc=2pt,boxrule=0.6pt]"
                           % inline(t.group(1)))
                out.append(md2tex.convert("\n".join(box[1:])))
            else:
                out.append(r"\begin{tcolorbox}[enhanced,breakable,colback=lgray,colframe=tblue,"
                           r"boxrule=0.5pt,arc=2pt,left=6pt,right=6pt,top=4pt,bottom=4pt]")
                out.append(md2tex.convert("\n".join(box)))
            out.append(r"\end{tcolorbox}")
            continue
        buf.append(raw)
        i += 1
    flush()
    return "\n".join(out)


PREAMBLE = r"""
%% Meme mise en page que les rapports de GCSE 2 (APEX, TP d'administration, FPGA, feuille de route)
\documentclass[12pt,a4paper]{article}
\usepackage{fontspec}
\directlua{luaotfload.add_fallback("repli",{"Cambria:mode=node;","Segoe UI Symbol:mode=node;"})}
\setmainfont{Latin Modern Roman}[RawFeature={fallback=repli}]
\setsansfont{Latin Modern Sans}[RawFeature={fallback=repli}]
\setmonofont{Latin Modern Mono}[RawFeature={fallback=repli}]
\newfontfamily\codefont{Consolas}[Scale=0.82]
\usepackage[french]{babel}
\frenchsetup{AutoSpacePunctuation=false}
\usepackage[a4paper,margin=2.5cm]{geometry}
\usepackage{graphicx}
\usepackage[table]{xcolor}
\usepackage{float,array,xltabular,caption,fvextra,listings,needspace,enumitem,url}
\usepackage[most]{tcolorbox}
\usepackage{tikz}
\usetikzlibrary{arrows.meta,shapes.geometric}
\usepackage[hidelinks,pdfauthor={COMPAORE Abdoul Djalilou},pdftitle={Mini-usine connectée - %(titre)s - GCSE 2}]{hyperref}
\urlstyle{tt}
\setcounter{tocdepth}{2}
\setcounter{secnumdepth}{2}
\definecolor{lblue}{RGB}{20,20,160}
\definecolor{tblue}{RGB}{20,20,160}
\definecolor{lgray}{gray}{0.94}
\definecolor{kw}{RGB}{0,0,160}
\definecolor{cm}{RGB}{0,110,40}
\colorlet{accent}{lblue}
\definecolor{axisc}{RGB}{110,110,110}
\definecolor{gridc}{RGB}{215,215,215}
\definecolor{quiet}{RGB}{90,90,90}
\captionsetup{labelsep=endash,font=small}
\captionsetup[table]{name=Tableau}
\renewcommand{\lstlistingname}{Code}
\setlength{\parindent}{0pt}
\setlength{\parskip}{0.55em}
\setlength{\emergencystretch}{3em}
\widowpenalty=10000
\clubpenalty=10000
\renewcommand{\arraystretch}{1.3}
\setlist{itemsep=2pt,topsep=3pt}
\DeclareRobustCommand{\code}[1]{\leavevmode{\ttfamily #1}}
\fvset{fontsize=\footnotesize,formatcom=\codefont,breaklines=true,breakanywhere=true}
\newtcolorbox{codebox}{breakable,enhanced,sharp corners,colback=lgray,colframe=black!45,
  boxrule=0.4pt,left=4pt,right=4pt,top=2pt,bottom=2pt,before skip=0.4em,after skip=0.6em}
\lstset{basicstyle=\codefont\small,keywordstyle=\color{kw}\bfseries,commentstyle=\color{cm}\itshape,
  backgroundcolor=\color{lgray},frame=single,rulecolor=\color{black!45},framerule=0.4pt,
  framesep=4pt,xleftmargin=18pt,xrightmargin=4pt,numbers=left,numberstyle=\tiny\color{black!60},
  numbersep=6pt,breaklines=true,breakatwhitespace=false,postbreak=\mbox{\hspace{1.4em}},
  columns=fullflexible,keepspaces=true,showstringspaces=false,aboveskip=0.6em,belowskip=0.6em,
  extendedchars=true,upquote=true}
\newenvironment{tablo}[1]
  {\par\small\setlength{\tabcolsep}{5pt}\def\LTcaptype{}\xltabular{\linewidth}{#1}}
  {\endxltabular\par}
"""

TITLEPAGE = r"""
\begin{document}
\begin{titlepage}
\thispagestyle{empty}
\centering
\vspace*{0.6cm}
\includegraphics[width=0.38\textwidth]{images/logo.jpg}

\vspace{2.2cm}
{\large\bfseries Génie en Cybersécurité et Systèmes Embarqués 2}\\[0.4em]
{\bfseries Technologies IoT : architectures, protocoles et applications}

\vspace{2.4cm}
\begin{tcolorbox}[colback=lgray,colframe=blue,arc=3mm,boxrule=0.4pt,halign=center,
                  left=6pt,right=6pt,top=8pt,bottom=8pt]
{\fontsize{26}{32}\selectfont %(titre)s}\\[0.8em]
{\large\bfseries Mini-usine connectée}\\[0.3em]
{\normalsize Maintenance prédictive par IA embarquée et cybersécurité\\ d'un convoyeur industriel connecté}
\end{tcolorbox}

\vfill
\noindent
\begin{minipage}[t]{0.55\textwidth}
\raggedright\textit{Réalisé par :}\\[0.2em]
\textbf{COMPAORE Abdoul Djalilou}
\end{minipage}\hfill
\begin{minipage}[t]{0.42\textwidth}
\raggedleft\textit{Encadré par :}\\[0.2em]
\textbf{Pr Zakaria MOUTAKKI}
\end{minipage}

\vspace{1.8cm}
Année Universitaire : 2026 - 2027
\vspace{0.8cm}
\end{titlepage}
\pagenumbering{arabic}
"""


def build(name):
    d = DOCS[name]
    srcs = d["src"] if isinstance(d["src"], list) else [d["src"]]
    body = convert("\n\n".join((HERE / s).read_text(encoding="utf-8") for s in srcs))
    tex = PREAMBLE % d + TITLEPAGE % d
    if d["toc"]:
        tex += r"\tableofcontents\clearpage" + "\n"
    tex += body + "\n\\end{document}\n"
    out = HERE / f"rapport_{name}.tex"
    out.write_text(tex, encoding="utf-8")
    for _ in range(3):
        r = subprocess.run(["lualatex", "-interaction=nonstopmode", "-halt-on-error", out.name],
                           cwd=HERE, capture_output=True, text=True, encoding="utf-8", errors="replace")
        if r.returncode:
            print(r.stdout[-3000:])
            raise SystemExit(f"echec de compilation : {out.name}")
    print("ecrit :", out.with_suffix(".pdf"))


if __name__ == "__main__":
    for n in sys.argv[1:] or DOCS:
        build(n)
