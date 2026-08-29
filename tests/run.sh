#!/usr/bin/env bash
set -euo pipefail

binary=${1:?binary path required}
project=$(cd "$(dirname "$0")/.." && pwd)
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
fixture_dir=$(cd "$(dirname "$0")/fixtures" && pwd)
fixture="$fixture_dir/workspace.json"
dsl_fixture="$fixture_dir/workspace.dsl"
knowledge_fixture="$fixture_dir/knowledge-graph.json"

[[ $($binary --version) == 'synapse-chart 0.1.0-alpha.1' ]]
$binary --help | grep -Fq 'interactive-html'
$binary --help | grep -Fq 'synapse-chart tui INPUT'
if command -v desktop-file-validate >/dev/null; then desktop-file-validate "$project/data/org.synapse.Chart.desktop"; fi
if command -v xmllint >/dev/null; then xmllint --noout "$project/data/application-vnd.synapse.chart.xml"; fi
python - "$project/docs/PROVENANCE.lock.json" <<'PY'
import json,sys
value=json.load(open(sys.argv[1]))
assert value['schema']=='synapse.chart.provenance/v1'
assert {item['id'] for item in value['references']}=={'c4-model-site','structurizr','structurizr-cli'}
assert all(len(item.get('documentSha256',item.get('licenseDocumentSha256','')))==64 for item in value['references'])
assert value['adaptedUpstreamCode']==[] and value['bundledFonts']==[]
assert value['bundledIcons']==[] and value['bundledRendererAssets']==[]
assert value['claims']=={'officialStructurizrRenderer':False,'c4Compatible':True,'structurizrWorkspaceCompatibleSafeProfile':True}
PY

inspect=$($binary inspect "$fixture" --format json)
printf '%s' "$inspect" | python -c '
import json,sys
j=json.load(sys.stdin)
assert j["schema"]=="synapse.chart.inspect/v1"
assert j["kind"]=="c4"
assert j["summary"]=={"elements":9,"relationships":3,"views":5}
assert j["viewsByKind"]=={"system-context":1,"container":1,"component":1,"dynamic":1,"deployment":1}
assert [v["key"] for v in j["views"]]==["SystemContext","Containers","Components","Runtime","Deployment"]
'

dsl_inspect=$($binary inspect "$dsl_fixture" --format json)
printf '%s' "$dsl_inspect" | python -c '
import json,sys
j=json.load(sys.stdin)
assert j["schema"]=="synapse.chart.inspect/v1"
assert j["name"]=="Synapse DSL Fixture"
assert j["summary"]=={"elements":7,"relationships":3,"views":5}
assert j["viewsByKind"]=={"system-context":1,"container":1,"component":1,"dynamic":1,"deployment":1}
assert [v["elements"] for v in j["views"]]==[2,3,3,3,2]
'

export SOURCE_DATE_EPOCH=1787732185
$binary build "$fixture" --output "$root/a.synchart" --format json >"$root/build.json"
$binary build "$fixture" --output "$root/b.synchart" --format json >/dev/null
cmp "$root/a.synchart" "$root/b.synchart"
python - "$root/a.synchart" "$root/build.json" <<'PY'
import hashlib,json,sys,zipfile
bundle,receipt=sys.argv[1:]
with zipfile.ZipFile(bundle) as z:
    assert z.namelist()==['manifest.json','model.json']
    manifest=json.loads(z.read('manifest.json'))
    model_data=z.read('model.json')
    model=json.loads(model_data)
assert manifest['schema']=='synapse.chart.bundle/v1'
assert manifest['kind']=='c4' and manifest['views']==5
assert model['schema']=='synapse.chart.model/v1' and model['kind']=='c4'
assert manifest['modelSha256']==hashlib.sha256(model_data).hexdigest()
r=json.load(open(receipt))
assert r['schema']=='synapse.chart.build/v1'
assert r['sha256']==hashlib.sha256(open(bundle,'rb').read()).hexdigest()
PY
$binary inspect "$root/a.synchart" --format json | python -c 'import json,sys;j=json.load(sys.stdin);assert j["summary"]["views"]==5'
$binary build "$dsl_fixture" --output "$root/dsl-a.synchart" --format json >/dev/null
$binary build "$dsl_fixture" --output "$root/dsl-b.synchart" --format json >/dev/null
cmp "$root/dsl-a.synchart" "$root/dsl-b.synchart"
$binary export "$root/dsl-a.synchart" --artifact svg --view Components --output "$root/dsl.svg" >/dev/null
grep -Fq 'Chart API' "$root/dsl.svg"
cat >"$root/flat.dsl" <<'DSL'
workspace "Flat IDs" "Explicit flat identifier mode." {
  !identifiers flat
  model {
    system = softwareSystem "System" "Scope" {
      console = container "Console" "UI" "C"
    }
  }
  views {
    container system "Containers" {
      include *
    }
  }
}
DSL
$binary inspect "$root/flat.dsl" --format json | python -c 'import json,sys;j=json.load(sys.stdin);assert j["summary"]=={"elements":2,"relationships":0,"views":1}'

$binary export "$root/a.synchart" --artifact svg --view SystemContext --output "$root/context.svg" --format json >"$root/svg.json"
$binary export "$root/a.synchart" --artifact interactive-html --view Containers --output "$root/chart.html" --format json >"$root/html.json"
python - "$root/context.svg" "$root/chart.html" "$root/svg.json" "$root/html.json" <<'PY'
import hashlib,json,sys
svg,html,sr,hr=sys.argv[1:]
s=open(svg,encoding='utf-8').read(); h=open(html,encoding='utf-8').read()
assert s.startswith('<?xml') and '<svg ' in s and 'C1 System Context' in s
assert hashlib.sha256(open(svg,'rb').read()).hexdigest()=='575fa1900bf5fe1fac7d061cd47f057741a01951f32daf3b72591447d2930585'
assert '<script>alert(1)</script>' not in s and '&lt;/script&gt;' in s
assert '<!doctype html>' in h and 'synapse.chart.model/v1' in h
assert 'pointerdown' in h and 'dblclick' in h and 'relationships' in h
assert '<script>alert(1)</script>' not in h and '\\u003c/script\\u003e' in h
assert 'https://' not in h and '<script src=' not in h
assert 'fetch(' not in h and 'XMLHttpRequest' not in h
assert 'eval(' not in h and 'innerHTML' not in h
for p,r in ((svg,sr),(html,hr)):
 data=open(p,'rb').read(); j=json.load(open(r))
 assert j['schema']=='synapse.chart.export/v1'
 assert j['sha256']==hashlib.sha256(data).hexdigest()
PY
if command -v node >/dev/null; then
  python - "$root/chart.html" "$root/chart.js" <<'PY'
import sys
text=open(sys.argv[1],encoding='utf-8').read()
script=text.split('<script>',1)[1].split('</script>',1)[0]
open(sys.argv[2],'w',encoding='utf-8').write(script)
PY
  node --check "$root/chart.js" >/dev/null
fi

# A typed Synapse Knowledge graph uses the shared scene without flattening C4.
$binary inspect "$knowledge_fixture" --format json >"$root/knowledge-inspect.json"
$binary export "$knowledge_fixture" --artifact svg --output "$root/knowledge-a.svg" --format json >"$root/knowledge-svg.json"
$binary export "$knowledge_fixture" --artifact svg --output "$root/knowledge-b.svg" >/dev/null
$binary export "$knowledge_fixture" --artifact interactive-html --output "$root/knowledge-a.html" --format json >"$root/knowledge-html.json"
$binary export "$knowledge_fixture" --artifact interactive-html --output "$root/knowledge-b.html" >/dev/null
cmp "$root/knowledge-a.svg" "$root/knowledge-b.svg"
cmp "$root/knowledge-a.html" "$root/knowledge-b.html"
python - "$root/knowledge-inspect.json" "$root/knowledge-a.svg" "$root/knowledge-a.html" \
         "$root/knowledge-svg.json" "$root/knowledge-html.json" <<'PY'
import hashlib,json,re,sys
inspect_path,svg_path,html_path,svg_receipt,html_receipt=sys.argv[1:]
i=json.load(open(inspect_path))
assert i['schema']=='synapse.chart.inspect/v1' and i['kind']=='knowledge-graph'
assert i['summary']=={'nodes':5,'edges':4,'unresolved':2}
assert i['views']==[{'key':'global','title':'Knowledge Graph','kind':'knowledge-graph','elements':5,'relationships':4}]
s=open(svg_path,encoding='utf-8').read(); h=open(html_path,encoding='utf-8').read()
assert s.startswith('<?xml') and 'Knowledge Graph' in s
assert all(value in s for value in ('Architecture.md','Home.md','docs/Guide.md'))
positions=[tuple(map(int,x)) for x in re.findall(r'<rect x="(\d+)" y="(\d+)" width="280" height="140"',s)]
assert len(positions)==5 and len(set(positions))==5
for index,left in enumerate(positions):
 for right in positions[index+1:]:
  assert not (abs(left[0]-right[0])<316 and abs(left[1]-right[1])<176)
assert 'synapse.chart.scene/v1' in h and 'Synapse Knowledge Graph' in h
assert 'pointerdown' in h and 'Search notes' in h and "textContent" in h
assert '<script src=' not in h and 'https://' not in h
assert 'fetch(' not in h and 'XMLHttpRequest' not in h
assert 'eval(' not in h and 'innerHTML' not in h
for path,receipt in ((svg_path,svg_receipt),(html_path,html_receipt)):
 data=open(path,'rb').read(); r=json.load(open(receipt))
 assert r['schema']=='synapse.chart.export/v1' and r['kind']=='knowledge-graph'
 assert r['view']=='global' and r['sha256']==hashlib.sha256(data).hexdigest()
PY
if command -v node >/dev/null; then
  python - "$root/knowledge-a.html" "$root/knowledge.js" <<'PY'
import sys
text=open(sys.argv[1],encoding='utf-8').read()
script=text.split('<script>',1)[1].split('</script>',1)[0]
open(sys.argv[2],'w',encoding='utf-8').write(script)
PY
  node --check "$root/knowledge.js" >/dev/null
fi
if $binary build "$knowledge_fixture" --output "$root/knowledge.synchart" >/dev/null 2>&1; then
  echo 'built unsupported knowledge bundle' >&2; exit 1
fi
if $binary export "$knowledge_fixture" --artifact svg --view global --output "$root/no-knowledge-view.svg" >/dev/null 2>&1; then
  echo 'accepted explicit C4 view selector for knowledge graph' >&2; exit 1
fi

# Interactive view publishes only to the private runtime directory and uses direct argv.
mkdir -m 0700 "$root/runtime" "$root/bin"
cat >"$root/bin/xdg-open" <<'SH'
#!/usr/bin/env sh
printf '%s\n' "$@" >"$SYNAPSE_TEST_VIEW_LOG"
SH
chmod 0755 "$root/bin/xdg-open"
view=$(PATH="$root/bin:/usr/bin" XDG_RUNTIME_DIR="$root/runtime" SYNAPSE_TEST_VIEW_LOG="$root/view.log" \
  $binary view "$root/a.synchart" --view SystemContext --format json)
printf '%s' "$view" | python -c 'import json,sys;j=json.load(sys.stdin);assert j["schema"]=="synapse.chart.view/v1" and j["opened"] is True and j["view"]=="SystemContext"'
view_path=$(<"$root/view.log")
[[ $view_path == "$root/runtime/synapse-chart/"*.html ]]
[[ $(stat -c %a "$view_path") == 600 ]]
grep -Fq '<!doctype html>' "$view_path"
knowledge_view=$(PATH="$root/bin:/usr/bin" XDG_RUNTIME_DIR="$root/runtime" SYNAPSE_TEST_VIEW_LOG="$root/knowledge-view.log" \
  $binary view "$knowledge_fixture" --format json)
printf '%s' "$knowledge_view" | python -c 'import json,sys;j=json.load(sys.stdin);assert j["schema"]=="synapse.chart.view/v1" and j["kind"]=="knowledge-graph" and j["view"]=="global" and j["opened"] is True'
knowledge_view_path=$(<"$root/knowledge-view.log")
[[ $knowledge_view_path == "$root/runtime/synapse-chart/"*.html ]]
grep -Fq 'synapse.chart.scene/v1' "$knowledge_view_path"

# The native C TUI is browser-independent, terminal-bound and navigable.
python - "$fixture" "$root/tui-control.json" <<'PY'
import json,sys
value=json.load(open(sys.argv[1]))
value['model']['people'][0]['name']='Terminal ESC \u001b]52;c;UE9JU09O\u0007 marker'
open(sys.argv[2],'w').write(json.dumps(value,separators=(',',':')))
PY
if command -v script >/dev/null && [[ -z ${ASAN_OPTIONS:-} ]]; then
  printf 'q' | LANG=C.UTF-8 LC_ALL=C.UTF-8 TERM=xterm-256color \
    script -qfec "stty cols 120 rows 36; '$binary' tui '$root/a.synchart' --view SystemContext" \
    /dev/null >"$root/tui.log" 2>&1
  grep -aFq 'Synapse Chart' "$root/tui.log"
  grep -aFq 'SystemContext' "$root/tui.log"
  grep -aFq 'Synapse Platform' "$root/tui.log"
  printf 'q' | LANG=it_IT.UTF-8 LC_ALL=it_IT.UTF-8 TERM=xterm-256color \
    script -qfec "stty cols 120 rows 36; '$binary' tui '$root/a.synchart' --view SystemContext" \
    /dev/null >"$root/tui-it.log" 2>&1
  cmp "$root/tui.log" "$root/tui-it.log"
  printf 'q' | LANG=C.UTF-8 LC_ALL=C.UTF-8 TERM=xterm-256color \
    script -qfec "stty cols 120 rows 36; '$binary' tui '$root/tui-control.json'" \
    /dev/null >"$root/tui-control.log" 2>&1
  python - "$root/tui-control.log" <<'PY'
import sys
value=open(sys.argv[1],'rb').read()
assert b'\x1b]52;' not in value
assert b'UE9JU09O' in value
PY
  printf ']\t/API\n?q' | LANG=C.UTF-8 LC_ALL=C.UTF-8 TERM=xterm-256color \
    script -qfec "stty cols 96 rows 28; '$binary' tui '$root/dsl-a.synchart'" \
    /dev/null >"$root/tui-navigation.log" 2>&1
  grep -aFq 'Containers' "$root/tui-navigation.log"
  grep -aFq 'Synapse Chart' "$root/tui-navigation.log"
  printf '>q' | LANG=C.UTF-8 LC_ALL=C.UTF-8 TERM=xterm-256color \
    script -qfec "stty cols 72 rows 20; '$binary' tui '$root/a.synchart' --view Runtime" \
    /dev/null >"$root/tui-dynamic.log" 2>&1
  grep -aFq 'Runtime' "$root/tui-dynamic.log"
  printf 'q' | LANG=C.UTF-8 LC_ALL=C.UTF-8 TERM=xterm-256color \
    script -qfec "stty cols 120 rows 36; '$binary' tui '$knowledge_fixture'" \
    /dev/null >"$root/tui-knowledge.log" 2>&1
  grep -aFq 'Knowledge Graph' "$root/tui-knowledge.log"
  grep -aFq 'Knowledge Home' "$root/tui-knowledge.log"
  printf 'q' | LANG=it_IT.UTF-8 LC_ALL=it_IT.UTF-8 TERM=xterm-256color \
    script -qfec "stty cols 120 rows 36; '$binary' tui '$knowledge_fixture'" \
    /dev/null >"$root/tui-knowledge-it.log" 2>&1
  cmp "$root/tui-knowledge.log" "$root/tui-knowledge-it.log"
fi
if $binary tui "$root/a.synchart" </dev/null >"$root/tui-no-terminal.out" \
     2>"$root/tui-no-terminal.err"; then
  echo 'native TUI accepted non-terminal input' >&2; exit 1
fi
grep -Fq 'requires an interactive terminal' "$root/tui-no-terminal.err"
if $binary tui "$knowledge_fixture" </dev/null >/dev/null 2>&1; then
  echo 'knowledge TUI accepted non-terminal input' >&2; exit 1
fi
if $binary tui "$root/a.synchart" --view missing </dev/null >/dev/null 2>&1; then
  echo 'native TUI accepted missing view' >&2; exit 1
fi

# No-overwrite publication is mandatory.
if $binary export "$fixture" --artifact svg --output "$root/context.svg" >/dev/null 2>&1; then
    echo 'overwrote existing artifact' >&2; exit 1
fi
if $binary build "$fixture" --output "$root/a.synchart" >/dev/null 2>&1; then
    echo 'overwrote existing bundle' >&2; exit 1
fi

# Hostile model inputs fail closed.
python - "$fixture" "$knowledge_fixture" "$root" <<'PY'
import json,pathlib,sys
src=json.load(open(sys.argv[1])); knowledge=json.load(open(sys.argv[2])); root=pathlib.Path(sys.argv[3])
bad=json.loads(json.dumps(src)); bad['model']['people'][0]['relationships'][0]['destinationId']='missing'
(root/'dangling.json').write_text(json.dumps(bad))
dup=json.loads(json.dumps(src)); dup['model']['people'].append(dict(dup['model']['people'][0]))
(root/'duplicate.json').write_text(json.dumps(dup))
(root/'workspace.dsl').write_text('workspace "missing description" {}\n')
(root/'include.dsl').write_text('workspace "x" "x" {\n!include remote.dsl\n}\n')
(root/'script.dsl').write_text('workspace "x" "x" {\n!script unsafe.kts\n}\n')
(root/'unknown.dsl').write_text('workspace "x" "x" {\nmodel {\nrun "command"\n}\n}\n')
(root/'invalid-utf8.dsl').write_bytes(b'workspace "x" "x" {\n\xff\n}\n')
(root/'long-line.dsl').write_text('workspace "x" "x" {\n'+'x'*17000+'\n}\n')
(root/'deep.dsl').write_text('workspace "x" "x" {\n'+'properties {\n'*70+'}\n'*70+'}\n')
(root/'many-tokens.dsl').write_text('workspace "x" "x" {\n'+' '.join('x' for _ in range(70))+'\n}\n')
(root/'trailing.json').write_text(json.dumps(src)+' trailing')
wrong=json.loads(json.dumps(knowledge)); wrong['summary']['nodes']+=1
(root/'knowledge-wrong-count.json').write_text(json.dumps(wrong))
dangling=json.loads(json.dumps(knowledge)); dangling['edges'][0]['destination']='missing.md'
(root/'knowledge-dangling.json').write_text(json.dumps(dangling))
traversal=json.loads(json.dumps(knowledge)); traversal['nodes'][0]['id']='../Escape.md'
(root/'knowledge-traversal.json').write_text(json.dumps(traversal))
duplicate=json.loads(json.dumps(knowledge)); duplicate['nodes'][1]['id']=duplicate['nodes'][0]['id']
(root/'knowledge-duplicate.json').write_text(json.dumps(duplicate))
status=json.loads(json.dumps(knowledge)); status['nodes'][0]['status']='unknown'
(root/'knowledge-status.json').write_text(json.dumps(status))
scope=json.loads(json.dumps(knowledge)); scope['scope']='missing.md'; scope['depth']=1
(root/'knowledge-scope.json').write_text(json.dumps(scope))
depth=json.loads(json.dumps(knowledge)); depth['depth']=1
(root/'knowledge-depth.json').write_text(json.dumps(depth))
hostile=json.loads(json.dumps(knowledge)); hostile['nodes'][1]['title']='</script><img src=x onerror=alert(1)>'
(root/'knowledge-hostile.json').write_text(json.dumps(hostile,separators=(',',':')))
PY
python - "$root/a.synchart" "$root/tampered.synchart" <<'PY'
import json,sys,zipfile
with zipfile.ZipFile(sys.argv[1]) as src:
 manifest=src.read('manifest.json'); model=json.loads(src.read('model.json'))
model['name']='tampered'
with zipfile.ZipFile(sys.argv[2],'w',compression=zipfile.ZIP_STORED) as out:
 out.writestr('manifest.json',manifest); out.writestr('model.json',json.dumps(model,separators=(',',':')))
PY
for bad in dangling.json duplicate.json workspace.dsl include.dsl script.dsl unknown.dsl invalid-utf8.dsl long-line.dsl deep.dsl many-tokens.dsl trailing.json tampered.synchart knowledge-wrong-count.json knowledge-dangling.json knowledge-traversal.json knowledge-duplicate.json knowledge-status.json knowledge-scope.json knowledge-depth.json; do
  if $binary inspect "$root/$bad" --format json >/dev/null 2>&1; then
    echo "accepted hostile input: $bad" >&2; exit 1
  fi
done
$binary export "$root/knowledge-hostile.json" --artifact interactive-html --output "$root/knowledge-hostile.html" >/dev/null
grep -Fq '\u003c/script\u003e\u003cimg src=x onerror=alert(1)\u003e' "$root/knowledge-hostile.html"
if grep -Fq '</script><img src=x onerror=alert(1)>' "$root/knowledge-hostile.html"; then exit 1; fi
ln -s "$knowledge_fixture" "$root/knowledge-link.json"
if $binary inspect "$root/knowledge-link.json" >/dev/null 2>&1; then exit 1; fi
if $binary inspect "$fixture" --format yaml >/dev/null 2>&1; then exit 1; fi
if $binary export "$fixture" --artifact plantuml --output "$root/no.puml" >/dev/null 2>&1; then exit 1; fi
if $binary export "$fixture" --artifact svg --view missing --output "$root/no.svg" >/dev/null 2>&1; then exit 1; fi

# A shell-looking path remains a plain argv operand.
hostile="$root/input;touch PWNED.json"
cp "$fixture" "$hostile"
$binary inspect "$hostile" --format json >/dev/null
hostile_dsl="$root/input;touch DSL-PWNED.dsl"
cp "$dsl_fixture" "$hostile_dsl"
$binary inspect "$hostile_dsl" --format json >/dev/null
ln -s "$dsl_fixture" "$root/link.dsl"
if $binary inspect "$root/link.dsl" >/dev/null 2>&1; then exit 1; fi
[[ ! -e PWNED && ! -e DSL-PWNED && ! -e "$root/PWNED" && ! -e "$root/DSL-PWNED" ]]

echo 'synapse-chart tests: PASS'
