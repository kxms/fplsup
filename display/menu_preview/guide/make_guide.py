"""Build one self-contained bilingual guide from both menu preview runs."""
import base64
from html import escape
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
root = Path(sys.argv[1])
sections = (HERE / "sections.txt").read_text().strip().split("\n\n")
css = (HERE / "style.css").read_text()
output = ['''<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>fpLSup · SIGMA fp L</title><style>''', css, '</style><body>']


def tr(s):
    parts = s.split("|")
    if len(parts) > 2:
        raise ValueError(s)
    return escape(parts[min(lang, len(parts)-1)])


def num(i):
    return str(i).zfill(2)


def group(i):
    if i == 2:
        return tr("入门|Getting started")
    if i <= 7:
        return tr("拍摄与色彩|Shooting and color")
    if i <= 11:
        return tr("显示与系统|Display and system")
    return tr("测试功能|Experimental features")


def link(slug, label):
    return f'<a href="#{code}/{slug}">{label}</a>'


def shot(name, label, mark=0):
    data = (root / (name.replace("#", code) + ".png")).read_bytes()
    url = base64.b64encode(data).decode()
    return f'<button class="shot m{mark}" aria-label="{label}"><img src="data:image/png;base64,{url}" alt="{label}"></button>'


for lang, code in enumerate(("zh", "en")):
    guide = tr("功能使用手册|Feature guide")
    entries = [("index", tr("目录|Contents"))]
    pages = []
    for i, block in enumerate(sections, 2):
        header, title, path, desc, *body = block.splitlines()
        slug, *pictures = header[1:].split()
        entries.append((slug, tr(title)))
        fields = {k: [] for k in "+!=>"}
        for line in body:
            fields[line[0]].append(line[1:])
        text = f'<h1>{tr(title)}</h1><div class="path">{tr(path)}</div><p class="desc">{tr(desc)}</p>'
        if slug == "tools":
            assert len(pictures) == len(fields[">"]) == len(fields["+"]) == 4
            text += '<div class="route">'
            for j, image in enumerate(pictures, 1):
                caption = tr(fields[">"][j-1])
                text += f'<div class="stage">{shot(image, caption, j)}<div><b>{num(j)}</b><h2>{caption}</h2><p>{tr(fields["+"][j-1])}</p></div></div>'
            text += '</div>'
        else:
            if pictures:
                text += '<div class="shots">' + ''.join(shot(im, tr(title) + " " + str(n)) for n, im in enumerate(pictures, 1)) + '</div>'
            steps = fields["+"]
            if len(steps) == 1:
                text += f'<p>{tr(steps[0])}</p>'
            else:
                text += '<ol>' + ''.join(f'<li>{tr(step)}</li>' for step in steps) + '</ol>'
            text += '<dl>'
            for row in fields["="]:
                label, desc = row.split("|", 1)
                text += f'<div><dt>{escape(label)}</dt><dd>{tr(desc)}</dd></div>'
            text += '</dl>'
        button = '<i class="disp" aria-hidden="true"></i>' if slug == "tools" else ''
        text += f'<aside>{button}{tr(fields["!"][0])}</aside>'
        pages.append(text)
    toc = ''
    old = ''
    for i, (slug, name) in enumerate(entries, 1):
        if i > 1 and group(i) != old:
            old = group(i)
            toc += f'<h3>{old}</h3>'
        toc += link(slug, f'<span>{num(i)}</span>{name}')
    contents = toc[toc.find("<h3>"):]
    intro = tr('适用于 SIGMA fp L 固件 3.02。菜单图为模拟画面，字体与实机略有差异。|For SIGMA fp L firmware 3.02. Simulated screens use substitute fonts.')
    pages.insert(0, f'<h1>fpLSup <em>{guide}</em></h1><p class="desc">{intro}</p><div class="index">{contents}</div>')
    switch = tr("English|简体中文")
    other = ("en", "zh")[lang]
    composer = f"https://kxms.github.io/fplsup-downloads/tools/card-composer/?lang={code}"
    output.append(f'''<main lang="{("zh-CN","en")[lang]}" id="{code}">
    <nav><header><strong>fpLSup</strong> <a class="switch" href="#{other}/index">{switch}</a></header>
    <a class="download" href="{composer}">{tr("下载卡包和 PDF|Download card package & PDFs")} ↗</a>
    <div class="toc">{toc}</div></nav><article>''')
    for i, ((slug, name), content) in enumerate(zip(entries, pages), 1):
        heading = group(i) if i > 1 else tr("独立项目手册|Independent project guide")
        footer = 'fpLSup     /     SIGMA fp L'
        if slug == "tools":
            footer = '<a href="https://www.sigma-global.com/en/support/download/fp_L_Manual_FW_Ver.3.0_FR_2.pdf#page=149">SIGMA fp L   /   pp. 39, 148–149</a>'
        if slug == "start":
            footer = f'<a href="{composer}">'+tr("打开卡包组合器 ↗|Open card composer ↗")+'</a>'
        prev = link(entries[i-2][0], '‹  '+entries[i-2][1]) if i > 1 else ''
        nxt = link(entries[i][0], entries[i][1]+'  ›') if i < len(entries) else ''
        output.append(f'''<section id="{code}/{slug}" class="{slug}">
        <div class="top"><a href="#{code}/index">SIGMA fp L  /  3.02</a><span>{heading}</span></div>
        {content}<footer><span>{footer}</span>{link("index", num(i))}</footer>
        <div class="next">{prev}{nxt}</div></section>''')
    output.append('</article></main>')
output.append('''<dialog aria-label="Zoom"><button aria-label="Close">×</button></dialog>
<script>
function show(){
 const [lang,key]=location.hash.slice(1).split('/');
 const code=lang==='en'?'en':'zh';
 const main=document.getElementById(code);
 const section=document.getElementById(code+'/'+(key==='testing'?'start':key))||main.querySelector('section');
 document.documentElement.lang=main.lang;
 document.querySelectorAll('main,section').forEach(el=>el.classList.toggle('active',el===main||el===section));
 main.querySelectorAll('.toc a').forEach(a=>a.classList.toggle('current',a.hash==='#'+section.id));
 main.querySelector('.switch').hash=(code==='zh'?'en':'zh')+'/'+section.id.split('/')[1];
 document.title='fpLSup · '+section.querySelector('h1').innerText;
 window.scrollTo(0,0);
}
addEventListener('hashchange',show);
show();
const dialog=document.querySelector('dialog');
document.querySelectorAll('.shot').forEach(el=>el.onclick=()=>{
 const copy=el.cloneNode(true);
 dialog.querySelector('.shot')?.remove();
 dialog.append(copy);dialog.showModal();
});
dialog.onclick=()=>dialog.close();
</script></body></html>''')
(root / "fpLSup.html").write_text(''.join(output), encoding='utf-8')
