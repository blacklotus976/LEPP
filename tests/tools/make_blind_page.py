# make_blind_page.py -- turns a make_ab_kit.py folder (pairNN_X.wav / pairNN_Y.wav + KEY_do_not_open.txt) into one listening page,
# index.html, in the same folder: for each pair two players and "X is the real amp" / "Y is the real amp" / "can't tell" buttons, plus how sure.
# The key is in the page only scrambled, and the score shows once every pair has an answer: how often you picked the real amp, and
# for each pair what it was (amp, settings) and whether you heard it. About half right = they cannot be told apart.
# Answers are kept in the browser (localStorage) so the page can be closed and opened again; "Copy results" gives a text to paste back.
#   python make_blind_page.py <kit dir> [title] [files]
import base64, html, json, os, re, sys

def main():
    kit = sys.argv[1]; title = sys.argv[2] if len(sys.argv) > 2 else "Blind test: real amp or LEPP?"
    key = {}
    for line in open(os.path.join(kit, "KEY_do_not_open.txt"), encoding="utf8"):
        m = re.match(r"(pair\d+): real = ([XY])\s+\((.*)\)\s*$", line.strip())
        if m: key[m.group(1)] = {"real": m.group(2), "what": m.group(3)}
    pairs = sorted(p for p in key if os.path.exists(os.path.join(kit, p + "_X.wav")))
    blob = base64.b64encode(json.dumps({p: key[p] for p in pairs})[::-1].encode()).decode()   # not a secret, just out of sight
    # the sound goes INSIDE the page (data: URIs): a page opened as a file, or in a viewer that shows it as data:, cannot reach the wav files
    # next to it, and its players stay greyed out. "files" as the 3rd argument links the wav files instead (a smaller page, for a web server).
    linked = len(sys.argv) > 3 and sys.argv[3] == "files"
    src = (lambda f: f) if linked else (lambda f: "data:audio/wav;base64," + base64.b64encode(open(os.path.join(kit, f), "rb").read()).decode())
    rows = "\n".join(f'''<section class="pair" data-p="{p}"><h2>{i + 1}. {p}</h2>
  <div class="players"><div><b>X</b><audio controls preload="metadata" src="{src(p + '_X.wav')}"></audio></div><div><b>Y</b><audio controls preload="metadata" src="{src(p + '_Y.wav')}"></audio></div></div>
  <div class="ans"><span>Which is the real amp?</span><button data-v="X">X</button><button data-v="Y">Y</button><button data-v="?">Can't tell</button>
  <span class="sure">How sure: <select><option value="">-</option>{''.join(f'<option>{k}</option>' for k in range(1, 6))}</select></span></div>
  <div class="note">What could you hear? <input type="text" placeholder="e.g. more fizz, mushier lows, softer attack"></div>
  <div class="reveal"></div></section>''' for i, p in enumerate(pairs))
    page = f'''<!DOCTYPE html><html><head><meta charset="utf-8"><title>{html.escape(title)}</title><style>
body{{font:15px/1.45 system-ui,Segoe UI,sans-serif;max-width:860px;margin:24px auto;padding:0 16px;color:#222;background:#fafafa}}
h1{{font-size:22px}} .pair{{background:#fff;border:1px solid #ddd;border-radius:8px;padding:12px 16px;margin:12px 0}}
.pair h2{{font-size:15px;margin:0 0 8px;color:#555}} .players{{display:flex;gap:16px;flex-wrap:wrap}} .players div{{display:flex;align-items:center;gap:8px}}
audio{{width:330px}} .ans{{margin-top:8px;display:flex;gap:8px;align-items:center;flex-wrap:wrap}} button{{padding:4px 14px;border:1px solid #aaa;border-radius:5px;background:#f2f2f2;cursor:pointer}}
button.on{{background:#2b6cb0;color:#fff;border-color:#2b6cb0}} .note input{{width:100%;margin-top:6px;padding:4px}} .reveal{{margin-top:6px;font-weight:600}}
.ok{{color:#2f855a}} .bad{{color:#c53030}} #score{{position:sticky;bottom:0;background:#fff;border-top:2px solid #2b6cb0;padding:10px 0}}
</style></head><body><h1>{html.escape(title)}</h1>
<p>Each pair is the <b>same guitar take</b> through a real amp (a capture of the real thing) and through LEPP at the <b>same knob settings</b>,
through the same cabinet, matched in loudness. Which side is real changes at random. Use headphones or good speakers, listen as often as you like,
and pick the one you think is the <b>real amp</b>. "Can't tell" is a good answer too. The score and what each pair was show when every pair has an answer.</p>
{rows}
<div id="score"><span id="count"></span> <button id="copy">Copy results</button> <button id="reset">Start again</button><div id="result"></div></div>
<script>
const K=JSON.parse(atob("{blob}").split("").reverse().join("")), S=JSON.parse(localStorage.getItem("blind_{os.path.basename(os.path.abspath(kit))}")||"{{}}");
const save=()=>localStorage.setItem("blind_{os.path.basename(os.path.abspath(kit))}",JSON.stringify(S));
document.querySelectorAll(".pair").forEach(sec=>{{const p=sec.dataset.p; S[p]=S[p]||{{}};
  sec.querySelectorAll("button").forEach(b=>{{if(S[p].v===b.dataset.v)b.classList.add("on");
    b.onclick=()=>{{S[p].v=b.dataset.v;sec.querySelectorAll("button").forEach(x=>x.classList.toggle("on",x===b));save();upd();}};}});
  const sel=sec.querySelector("select"); sel.value=S[p].s||""; sel.onchange=()=>{{S[p].s=sel.value;save();}};
  const t=sec.querySelector("input"); t.value=S[p].n||""; t.oninput=()=>{{S[p].n=t.value;save();}};}});
function upd(){{const ps=Object.keys(K), done=ps.filter(p=>S[p]&&S[p].v); document.getElementById("count").textContent=done.length+" of "+ps.length+" answered";
  if(done.length<ps.length){{document.getElementById("result").textContent="";return;}}
  let right=0,tell=0; ps.forEach(p=>{{const a=S[p].v,r=K[p].real,sec=document.querySelector('[data-p="'+p+'"] .reveal');
    if(a!=="?")tell++; if(a===r)right++;
    sec.innerHTML=(a==="?"?"Can't tell":a===r?'<span class=bad>You found the real amp (LEPP gave itself away)</span>':'<span class=ok>You took LEPP for the real amp</span>')+" &middot; real was "+r+" &middot; "+K[p].what;}});
  document.getElementById("result").innerHTML="<b>Picked the real amp "+right+" of "+tell+" times you chose</b> ("+(tell?Math.round(100*right/tell):0)+" %). 50 % = LEPP cannot be told from the real amp; near 100 % = it can.";}}
document.getElementById("copy").onclick=()=>{{const t=Object.keys(K).map(p=>p+": "+(S[p].v||"-")+" sure "+(S[p].s||"-")+" | "+(S[p].n||"")).join("\\n");navigator.clipboard.writeText(t);}};
document.getElementById("reset").onclick=()=>{{if(confirm("Clear every answer?")){{localStorage.removeItem("blind_{os.path.basename(os.path.abspath(kit))}");location.reload();}}}};
upd();
</script></body></html>'''
    open(os.path.join(kit, "index.html"), "w", encoding="utf8").write(page); print("wrote", os.path.join(kit, "index.html"), len(pairs), "pairs")

if __name__ == "__main__": main()
