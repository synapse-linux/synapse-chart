#!/usr/bin/env bash
set -euo pipefail

binary=${1:?binary path required}
project=$(cd "$(dirname "$0")/.." && pwd)
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
fixture=$(cd "$(dirname "$0")/fixtures" && pwd)/workspace.json

[[ $($binary --version) == 'synapse-chart 0.1.0-alpha.1' ]]
$binary --help | grep -Fq 'interactive-html'
if command -v desktop-file-validate >/dev/null; then desktop-file-validate "$project/data/org.synapse.Chart.desktop"; fi
if command -v xmllint >/dev/null; then xmllint --noout "$project/data/application-vnd.synapse.chart.xml"; fi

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

$binary export "$root/a.synchart" --artifact svg --view SystemContext --output "$root/context.svg" --format json >"$root/svg.json"
$binary export "$root/a.synchart" --artifact interactive-html --view Containers --output "$root/chart.html" --format json >"$root/html.json"
python - "$root/context.svg" "$root/chart.html" "$root/svg.json" "$root/html.json" <<'PY'
import hashlib,json,sys
svg,html,sr,hr=sys.argv[1:]
s=open(svg,encoding='utf-8').read(); h=open(html,encoding='utf-8').read()
assert s.startswith('<?xml') and '<svg ' in s and 'C1 System Context' in s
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

# No-overwrite publication is mandatory.
if $binary export "$fixture" --artifact svg --output "$root/context.svg" >/dev/null 2>&1; then
    echo 'overwrote existing artifact' >&2; exit 1
fi
if $binary build "$fixture" --output "$root/a.synchart" >/dev/null 2>&1; then
    echo 'overwrote existing bundle' >&2; exit 1
fi

# Hostile model inputs fail closed.
python - "$fixture" "$root" <<'PY'
import json,pathlib,sys
src=json.load(open(sys.argv[1])); root=pathlib.Path(sys.argv[2])
bad=json.loads(json.dumps(src)); bad['model']['people'][0]['relationships'][0]['destinationId']='missing'
(root/'dangling.json').write_text(json.dumps(bad))
dup=json.loads(json.dumps(src)); dup['model']['people'].append(dict(dup['model']['people'][0]))
(root/'duplicate.json').write_text(json.dumps(dup))
(root/'workspace.dsl').write_text('workspace "not JSON" {}\n')
(root/'trailing.json').write_text(json.dumps(src)+' trailing')
PY
python - "$root/a.synchart" "$root/tampered.synchart" <<'PY'
import json,sys,zipfile
with zipfile.ZipFile(sys.argv[1]) as src:
 manifest=src.read('manifest.json'); model=json.loads(src.read('model.json'))
model['name']='tampered'
with zipfile.ZipFile(sys.argv[2],'w',compression=zipfile.ZIP_STORED) as out:
 out.writestr('manifest.json',manifest); out.writestr('model.json',json.dumps(model,separators=(',',':')))
PY
for bad in dangling.json duplicate.json workspace.dsl trailing.json tampered.synchart; do
  if $binary inspect "$root/$bad" --format json >/dev/null 2>&1; then
    echo "accepted hostile input: $bad" >&2; exit 1
  fi
done
if $binary inspect "$fixture" --format yaml >/dev/null 2>&1; then exit 1; fi
if $binary export "$fixture" --artifact plantuml --output "$root/no.puml" >/dev/null 2>&1; then exit 1; fi
if $binary export "$fixture" --artifact svg --view missing --output "$root/no.svg" >/dev/null 2>&1; then exit 1; fi

# A shell-looking path remains a plain argv operand.
hostile="$root/input;touch PWNED.json"
cp "$fixture" "$hostile"
$binary inspect "$hostile" --format json >/dev/null
[[ ! -e PWNED && ! -e "$root/PWNED" ]]

echo 'synapse-chart tests: PASS'
