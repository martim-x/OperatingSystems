"""Build Lab 7 with BstuReportBuilder on PYTHONPATH."""
import os
from pathlib import Path
import shutil
import sys
import tempfile

from docx import Document
from docx.oxml import OxmlElement
from docx.oxml.ns import qn
from docx.shared import Mm, Pt
from app import DEFAULT_TEMPLATE
from app import __main__ as cli
from app.render import docx_toc_patch


def make_template(path):
    doc = Document(DEFAULT_TEMPLATE)
    for section in doc.sections:
        section.left_margin = Mm(30)
        section.right_margin = Mm(15)
        section.top_margin = Mm(20)
        section.bottom_margin = Mm(20)
    section = doc.sections[-1]
    width = section.page_width - section.left_margin - section.right_margin
    docx_toc_patch.TEXT_WIDTH_TWIPS = round(width / 635)
    doc.save(path)


def build_with_layout(model, out_path, *args, **kwargs):
    entries = base_build(model, out_path, *args, **kwargs)
    doc = Document(out_path)
    appendix = False
    paragraphs = doc.paragraphs
    for i, p in enumerate(paragraphs):
        text, style = p.text, p.style.name
        if style == 'Титульный лист' and text.startswith(('Студент ', 'Марушко ', 'Проверил:')):
            p.paragraph_format.left_indent = Mm(78)
        elif style == 'Подраздел' and text.startswith(('2.2 ', '2.4 ', '4.2 ')):
            p.paragraph_format.page_break_before = True
        elif style == 'Текст' and text.startswith('В Linux первый процесс завершился'):
            p.paragraph_format.page_break_before = True
        if text == 'ПРИЛОЖЕНИЕ А':
            appendix = True
        if not (appendix and style == 'Normal' and '\n' in text):
            continue
        caption = paragraphs[i + 1].text
        p.paragraph_format.keep_together = False
        leading = 11.25 if caption.startswith('Листинг А.7 ') else 13.5 if caption.startswith('Листинг А.8 ') else 12
        p.paragraph_format.line_spacing = Pt(leading)
        if caption.startswith(('Листинг А.7 ', 'Листинг А.8 ', 'Листинг А.9 ')):
            for run in p.runs:
                spacing = OxmlElement('w:spacing')
                spacing.set(qn('w:val'), '-12')
                run._r.get_or_add_rPr().insert_element_before(spacing, 'w:sz', 'w:szCs')
    doc.save(out_path)
    return entries


base_build = cli.build


def main():
    build = Path(__file__).resolve().parent
    if os.name == 'nt' and (pdfinfo := shutil.which('pdfinfo.exe')):
        os.environ['PATH'] = str(Path(pdfinfo).parent) + os.pathsep + os.environ['PATH']
    with tempfile.TemporaryDirectory(prefix='lab7-template-') as tmp:
        template = Path(tmp) / 'template.docx'
        make_template(template)
        cli.build = build_with_layout
        try:
            return cli.main(['build', str(build / 'report.json'), '-o',
                             str(build.parent / 'lab7.docx'), '--template', str(template),
                             '--pdf', '--check', '--no-compress-images', '--strict'])
        finally:
            cli.build = base_build


if __name__ == '__main__':
    sys.exit(main())
