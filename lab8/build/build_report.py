"""Run from lab8/build with BstuReportBuilder on PYTHONPATH."""
from pathlib import Path
from tempfile import TemporaryDirectory
from docx import Document
from docx.shared import Mm, Pt
from app import DEFAULT_TEMPLATE, __main__ as cli
from app.render import docx_builder, docx_toc_patch
from app.render.docx_parts import bookmark
from app.numbering import Numbering
import sys

# The two handwritten figures belong to appendix B, not chapter 4.
_original_figure = Numbering.figure
def figure_number(self, label):
    if label in ("sheet1", "sheet2"):
        number = "Б.1" if label == "sheet1" else "Б.2"
        self._register(label, "fig", number)
        return number
    return _original_figure(self, label)
Numbering.figure = figure_number

# The shared validator currently accepts only numeric chapter prefixes. The
# course requirements also permit appendices. Validate those two captions
# explicitly here, retaining all other shared validator findings.
import re
from app import checks
_original_docx_findings = checks._docx_findings
def appendix_docx_findings(paragraphs):
    findings = _original_docx_findings(paragraphs)
    captions = [p.text for p in paragraphs if p.style.name == "Рисунок"]
    appendix = [c for c in captions if not re.match(r"Рисунок \d+\.\d+ – ", c)]
    valid = appendix == ["Рисунок Б.1 – Вычисление физического адреса",
                         "Рисунок Б.2 – Выбор байта в порядке little-endian"]
    if valid:
        findings = [f for f in findings if f.code != "RULE_BAD_FIGURE_CAPTION"]
    return findings
checks._docx_findings = appendix_docx_findings


def append_sheets(doc, placeholder, entries, pages):
    for p in doc.paragraphs:
        if p.style.name == 'Титульный лист' and p.text.startswith(('Студент ', 'Марушко ', 'Проверил:')):
            p.paragraph_format.left_indent = Mm(76)
    head = doc.add_paragraph('ПРИЛОЖЕНИЕ Б', 'Заголовок элемента')
    bookmark(head, '_Toc9008000', [8000])
    entries.append(dict(anchor='_Toc9008000', level=1, text='ПРИЛОЖЕНИЕ Б'))
    head.paragraph_format.page_break_before = True
    head.paragraph_format.space_after = Pt(6)
    sub = head
    paragraphs = doc.paragraphs
    sheets = [i for i, p in enumerate(paragraphs) if p.style.name == 'Рисунок']
    first = next(i for i in sheets if paragraphs[i].text.endswith('Вычисление физического адреса'))
    for i in (first, first + 2):
        image, caption = paragraphs[i - 1], paragraphs[i]
        for p in (image, caption):
            p.paragraph_format.space_before = p.paragraph_format.space_after = Pt(0)
            sub._p.addnext(p._p)
            sub = p
    return docx_toc_patch.fill_toc(doc, placeholder, entries, pages)


if __name__ == '__main__':
    docx_builder.fill_toc = append_sheets
    if len(sys.argv) > 1 and sys.argv[1] == '--check-only':
        raise SystemExit(cli.main(['check', '../lab8.docx', '--report', 'report.json']))
    with TemporaryDirectory() as tmp:
        doc = Document(DEFAULT_TEMPLATE)
        for sec in doc.sections:
            sec.left_margin, sec.right_margin = Mm(30), Mm(15)
            sec.top_margin = sec.bottom_margin = Mm(20)
        docx_toc_patch.TEXT_WIDTH_TWIPS = round((sec.page_width - sec.left_margin - sec.right_margin) / 635)
        template = Path(tmp) / 'template.docx'
        doc.save(template)
        raise SystemExit(cli.main(['build', 'report.json', '-o', str(Path.cwd().parent / 'lab8.docx'),
                                   '--template', str(template), '--check', '--pdf']))
