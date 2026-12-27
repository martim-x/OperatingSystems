"""Build the canonical lab9 report using the shared BstuReportBuilder."""
import json
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
from docx import Document
from docx.shared import Mm
from app import DEFAULT_TEMPLATE, __main__ as cli
from app.render import docx_builder, docx_toc_patch

HERE=Path(__file__).resolve().parent
MODEL=HERE/'report.json'
OUTPUT=HERE.parent/'lab9.docx'

def fill_toc(doc, placeholder, entries, pages):
    for p in doc.paragraphs:
        if p.style.name == 'Титульный лист' and p.text.startswith(('Студент ', 'Марушко ', 'Проверил:')):
            p.paragraph_format.left_indent=Mm(76)
    # Long listings must flow immediately after the appendix heading.
    # LibreOffice can otherwise move an entire multi-page paragraph forward.
    in_appendix=False
    for p in doc.paragraphs:
        if p.text == 'ПРИЛОЖЕНИЕ А':
            in_appendix=True
        elif in_appendix and p._p.xpath('./w:pPr/w:pBdr'):
            p.paragraph_format.keep_together=False
            p.paragraph_format.keep_with_next=False
            p.paragraph_format.page_break_before=False
    return docx_toc_patch.fill_toc(doc, placeholder, entries, pages)

if __name__=='__main__':
    docx_builder.fill_toc=fill_toc
    if '--check-only' in sys.argv:
        raise SystemExit(cli.main(['check',str(OUTPUT),'--report',str(MODEL)]))
    model=json.loads(MODEL.read_text(encoding='utf-8'))
    # The source files are authoritative; refresh the report listings before assembly.
    for item in model['listings']:
        item['code']=(HERE.parent/item['title']).read_text(encoding='utf-8')
    MODEL.write_text(json.dumps(model,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    with TemporaryDirectory() as tmp:
        doc=Document(DEFAULT_TEMPLATE)
        # Ordinary sections flow naturally; preserve title, TOC and appendix structure.
        doc.styles["Раздел"].paragraph_format.page_break_before=False
        for sec in doc.sections:
            sec.left_margin,sec.right_margin=Mm(30),Mm(15)
            sec.top_margin=sec.bottom_margin=Mm(20)
        docx_toc_patch.TEXT_WIDTH_TWIPS=round((sec.page_width-sec.left_margin-sec.right_margin)/635)
        template=Path(tmp)/'template.docx'
        doc.save(template)
        raise SystemExit(cli.main(['build',str(MODEL),'-o',str(OUTPUT),'--template',str(template),'--check','--pdf','--no-compress-images']))
