"""Run from lab8/build with BstuReportBuilder on PYTHONPATH."""
from pathlib import Path
from tempfile import TemporaryDirectory
from docx import Document
from docx.shared import Mm, Pt
from app import DEFAULT_TEMPLATE, __main__ as cli
from app.render import docx_builder, docx_toc_patch
from app.render.docx_parts import bookmark


def append_sheets(doc, placeholder, entries, pages):
    for p in doc.paragraphs:
        if p.style.name == 'Титульный лист' and p.text.startswith(('Студент ', 'Марушко ', 'Проверил:')):
            p.paragraph_format.left_indent = Mm(76)
    title = 'Рукописный расчёт для варианта 2'
    head = doc.add_paragraph('ПРИЛОЖЕНИЕ Б', 'Заголовок элемента')
    bookmark(head, '_Toc9008000', [8000])
    entries.append(dict(anchor='_Toc9008000', level=1, text='ПРИЛОЖЕНИЕ Б. ' + title))
    sub = doc.add_paragraph(title, 'Заголовок элемента')
    sub.paragraph_format.page_break_before = False
    head.paragraph_format.space_after = Pt(6)
    sub.paragraph_format.space_after = Pt(6)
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
