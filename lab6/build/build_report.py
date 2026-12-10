"""Build the Lab 6 report with BstuReportBuilder on PYTHONPATH."""
from pathlib import Path
import sys
import tempfile

from docx import Document
from docx.shared import Mm, Pt

from app import DEFAULT_TEMPLATE
from app import __main__ as cli
from app.render import docx_toc_patch


def build_with_layout(model, out_path, *args, **kwargs):
    entries = base_build(model, out_path, *args, **kwargs)
    doc = Document(out_path)
    doc.styles['Изображение'].paragraph_format.keep_with_next = False
    in_appendix = False
    for paragraph in doc.paragraphs:
        if paragraph.text == 'ПРИЛОЖЕНИЕ А':
            in_appendix = True
        if in_appendix and paragraph.style.name == 'Normal' and '\n' in paragraph.text:
            paragraph.paragraph_format.line_spacing = Pt(12)
    doc.save(out_path)
    return entries


base_build = cli.build


def main():
    directory = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory(prefix='lab6-report-') as tmp:
        template = Path(tmp) / 'template.docx'
        doc = Document(DEFAULT_TEMPLATE)
        for section in doc.sections:
            section.left_margin = Mm(30)
            section.right_margin = Mm(15)
            section.top_margin = Mm(20)
            section.bottom_margin = Mm(20)
        section = doc.sections[-1]
        width = section.page_width - section.left_margin - section.right_margin
        docx_toc_patch.TEXT_WIDTH_TWIPS = round(width / 635)
        doc.save(template)
        cli.build = build_with_layout
        try:
            return cli.main(['build', str(directory / 'report.json'), '-o',
                             str(directory.parent / 'lab6.docx'), '--template', str(template),
                             '--pdf', '--check', '--no-compress-images', '--strict'])
        finally:
            cli.build = base_build


if __name__ == '__main__':
    sys.exit(main())
