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

# Retain the report's established title layout; figures are numbered in chapter 4.
def adjust_title(doc, placeholder, entries, pages):
    for p in doc.paragraphs:
        if p.style.name == 'Титульный лист' and p.text.startswith(('Студент ', 'Марушко ', 'Проверил:')):
            p.paragraph_format.left_indent = Mm(76)
    return docx_toc_patch.fill_toc(doc, placeholder, entries, pages)


if __name__ == '__main__':
    docx_builder.fill_toc = adjust_title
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
