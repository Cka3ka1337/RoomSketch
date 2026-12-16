#!/usr/bin/env bash
# Выпуск релиза: bash tools/release.sh 1.0.1 "Что нового (markdown, \n = новая строка)"
# Собирает build.bat, коммитит и пушит изменения, создаёт релиз на GitHub и прикладывает dist/RoomSketch.exe.
# Токен берётся из git credential manager. Вывод — только ссылки/ошибки.
set -e
cd "$(dirname "$0")/.."
VER="$1"; NOTES="$2"
[ -n "$VER" ] && [ -n "$NOTES" ] || { echo "usage: tools/release.sh <версия> <что нового>"; exit 1; }
REPO=Cka3ka1337/RoomSketch
# версия в ресурсах exe (EZ_VER a,b,c,0)
IFS=. read -r A B C <<<"$VER"
sed -i -E "s/^#define EZ_VER [0-9,]+/#define EZ_VER $A,$B,${C:-0},0/; s/^#define EZ_VER_S \"[0-9.]+\"/#define EZ_VER_S \"$A.$B.${C:-0}.0\"/" res/ezroom.rc
taskkill //F //IM RoomSketch.exe >/dev/null 2>&1 || true
OUT=$(powershell -NoProfile -Command "& '.\build.bat'" 2>&1 | iconv -f cp866 -t utf-8)
echo "$OUT" | grep -q '^OK' || { echo "$OUT" | grep -iE "error|fatal"; echo "СБОРКА НЕ УДАЛАСЬ"; exit 1; }
git add -A
git diff --cached --quiet || git commit -q -m "Релиз $VER

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
git push -q origin main
T=$(printf 'protocol=https\nhost=github.com\n\n' | git credential fill 2>/dev/null | sed -n 's/^password=//p')
[ -n "$T" ] || { echo "нет токена GitHub"; exit 1; }
BODY=$(python -c "import json,sys;print(json.dumps({'tag_name':'v'+sys.argv[1],'target_commitish':'main','name':'RoomSketch '+sys.argv[1],'body':'**Установка:** скачайте RoomSketch.exe, запустите SteamVR, затем программу.\n\n**Что нового:**\n'+sys.argv[2].replace('\\n','\n')+'\n\nТребуется Windows 10/11 x64 и SteamVR.'}))" "$VER" "$NOTES")
ID=$(curl -s -X POST -H "Authorization: Bearer $T" -H "Accept: application/vnd.github+json" "https://api.github.com/repos/$REPO/releases" -d "$BODY" | python -c "import sys,json;d=json.load(sys.stdin);print(d.get('id') or ('ERR '+str(d.get('message'))+' '+str(d.get('errors',''))))")
case "$ID" in ERR*) echo "$ID"; exit 1;; esac
curl -s -X POST -H "Authorization: Bearer $T" -H "Content-Type: application/octet-stream" --data-binary @dist/RoomSketch.exe \
  "https://uploads.github.com/repos/$REPO/releases/$ID/assets?name=RoomSketch.exe" | python -c "import sys,json;d=json.load(sys.stdin);print(d.get('browser_download_url') or d)"
echo "https://github.com/$REPO/releases/tag/v$VER"
