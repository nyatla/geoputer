#pragma once

namespace geoputer::wifi {
inline constexpr char PortalPage[] = R"PORTAL(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="format-detection" content="telephone=no">
<title>Connected to Geoputer</title>
<style>
:root{color-scheme:light dark;--line:#8c989f;--accent:#155a76;--action:#fff}
@media(prefers-color-scheme:dark){:root{--accent:#9bd7ee;--action:#15252d}}
*{box-sizing:border-box}
[hidden]{display:none!important}
body{margin:0;background:Canvas;color:CanvasText;font:16px/1.6 system-ui,sans-serif}
main{max-width:34rem;margin:auto;padding:clamp(16px,5vw,32px)}
header{display:flex;justify-content:flex-end;margin-bottom:1.2rem}
select{font:inherit;color:inherit;background:Canvas;border:1px solid var(--line);border-radius:4px;padding:6px 10px;min-height:44px}
h1{font-size:clamp(1.45rem,5vw,2rem);line-height:1.25;margin:0 0 .65rem}
p{margin:0 0 .8rem}
.open{display:block;margin:1.35rem 0 1.5rem;padding:.8rem .65rem;background:var(--accent);color:var(--action);border-radius:5px;text-align:center;text-wrap:balance;text-decoration:none;font-size:clamp(1.25rem,4vw,1.45rem);font-weight:650;line-height:1.35}
.open:focus-visible,select:focus-visible{outline:2px solid var(--accent);outline-offset:3px}
section{border-top:1px solid var(--line);padding-top:1rem}
h2{font-size:1rem;margin:0 0 .45rem}
.address{display:block;font:600 1.12rem/1.5 ui-monospace,monospace;margin:.3em 0 .8rem;overflow-wrap:anywhere}
</style>
</head>
<body>
<main>
<header><select id="language" aria-label="Language / 表示言語">
<option value="ja" lang="ja">日本語</option>
<option value="en" lang="en" selected>English</option>
</select></header>
<h1 id="title">Connected to Geoputer</h1>
<p id="intro">Open the management page in your browser to view or download files.</p>
<a id="open" class="open" href="/?from=connect" target="_blank" rel="noopener">Open management page in browser</a>
<section id="browser-help" aria-labelledby="help-title">
<h2 id="help-title">If the button doesn’t open your browser</h2>
<p id="help">Stay connected to Geoputer Wi-Fi and enter this address in your browser:</p>
<code class="address" id="address">http://192.168.4.1/</code>
<p id="iphone">On iPhone, choose <strong>Without Internet</strong> if prompted, then open Safari.</p>
</section>
</main>
<script>
'use strict';
const messages={
 ja:{
  title:'Geoputerに接続しました',
  intro:'ファイルの閲覧や保存は、ブラウザーで管理画面を開いて行えます。',
  open:'ブラウザーで管理画面を開く',
  'help-title':'ボタンで開けない場合',
  help:'GeoputerのWi-Fiに接続したまま、ブラウザーのアドレス欄に以下を入力してください。',
  iphone:'iPhoneで「インターネットなしで使用」が表示されたら、それを選んでからSafariを開いてください。'
 },
 en:{
  title:'Connected to Geoputer',
  intro:'Open the management page in your browser to view or download files.',
  open:'Open management page in browser',
  'help-title':'If the button doesn’t open your browser',
  help:'Stay connected to Geoputer Wi-Fi and enter this address in your browser:',
  iphone:'On iPhone, choose Without Internet if prompted, then open Safari.'
 }
};
const language=document.getElementById('language');
function show(value){
 document.documentElement.lang=value;
 document.title=messages[value].title;
 for(const [id,text] of Object.entries(messages[value]))document.getElementById(id).textContent=text;
 language.value=value;
}
document.getElementById('address').textContent=location.origin+'/';
if(location.hash==='#browser-help')document.getElementById('open').hidden=true;
language.addEventListener('change',()=>show(language.value));
show(/^ja(?:-|$)/i.test(navigator.language||'')?'ja':'en');
</script>
</body>
</html>)PORTAL";
}  // namespace geoputer::wifi
