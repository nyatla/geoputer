const {chromium}=require(process.env.RGP_PLAYWRIGHT_MODULE||'playwright');
const fs=require('fs'),assert=require('assert'),path=require('path'),os=require('os'),http=require('http');
const screenshots=process.env.RGP_WIFI_SCREENSHOTS||fs.mkdtempSync(path.join(os.tmpdir(),'rgp-wifi-browser-'));
const root=process.argv[2]||path.resolve(__dirname,'..');
const extract=(file,delimiter)=>fs.readFileSync(path.join(root,'application/wifi',file),'utf8').split('R"'+delimiter+'(')[1].split(')'+delimiter+'"')[0];
const html=extract('WifiWeb.h','RGP');
const portal=extract('WifiPortal.h','PORTAL');
const labels={
 ja:{info:'情報',files:'ファイル',datasets:'データセット',ready:'SDカードを操作できます。',soon:'準備中です。',actions:'操作',edit:'開く・編集',download:'ダウンロード',remove:'削除',saved:'保存しました',replace:'上書きしますか？',page:n=>`${n} ページ`,mode:'Wi-Fi管理',alertVolume:'アラート音量',restarting:'再起動しています。端末の画面を確認してください。',noSd:'SDカードが利用できません。端末を確認してください。'},
 en:{info:'Info',files:'Files',datasets:'Datasets',ready:'SD card is ready.',soon:'Coming soon.',actions:'Actions',edit:'Open / edit',download:'Download',remove:'Delete',saved:'Saved',replace:'Replace this file?',page:n=>`Page ${n}`,mode:'Wi-Fi management',alertVolume:'Alert volume',restarting:'Restarting. Check the device screen.',noSd:'SD card unavailable. Check the device.'}
};
const status={session:'token',usable:true,version:'host-test',sd:'MOUNTED',ssid:'Geoputer-1234',total:1e9,free:5e8,dataset:1,language:0,logInterval:10,flushInterval:10,screenTimeout:60,wordbookLanguage:'ja',brightness:40,alertVolume:2,power:2};
const json=(route,code,body)=>route.fulfill({status:code,contentType:'application/json',body:JSON.stringify(body)});
const noOverflow=async(page,label)=>assert(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth),label);
const idle=page=>page.waitForFunction(()=>!document.getElementById('refreshInfo').disabled);
(async()=>{
 const browser=await chromium.launch({headless:true,args:['--no-sandbox']});
 for(const [userAgent,suffix,android] of [
  ['Mozilla/5.0 (Linux; Android 15)','',true],
  ['Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X)','',false],
  ['Mozilla/5.0 (Windows NT 10.0)','',false],
  ['Mozilla/5.0 (X11; Linux x86_64)','?android=1',true]
 ]){
  const context=await browser.newContext({userAgent,locale:'ja-JP',viewport:{width:320,height:720}});
  const page=await context.newPage();
  await page.route('http://192.168.4.1/**',route=>{
   const pathname=new URL(route.request().url()).pathname;
   if(pathname==='/api/status')return json(route,200,status);
   if(pathname==='/api/list')return json(route,200,{entries:[],more:false});
   return route.fulfill({contentType:'text/html',body:pathname==='/'?html:portal});
  });
  await page.goto('http://192.168.4.1/connect'+suffix);
  assert.equal(await page.locator('h1').innerText(),'Geoputerに接続しました');
  assert.equal(await page.locator('#android-help').isVisible(),android);
  assert.equal(await page.getByRole('link',{name:'管理画面を開く',exact:true}).count(),android?1:0);
  await page.locator('#language').selectOption('en');
  assert.equal(await page.locator('h1').innerText(),'Connected to Geoputer');
  const open=page.getByRole('link',{name:'Open management page',exact:true});
  assert.equal(await open.count(),android?1:0);
  await noOverflow(page,'connection guide overflow');
  if(android){
   await open.click();
   await page.waitForURL('http://192.168.4.1/');
   assert.equal(context.pages().length,1,'management opens inside the current login window');
   await page.locator('#filesPanel').waitFor();
  }
  await context.close();
 }
 console.log('PASS portal guide: Japanese/English, only Android opens management, same login window');
 for(const language of ['ja','en'])for(const width of [320,390,768,1280]){
  const l=labels[language];
  const context=await browser.newContext({locale:language==='ja'?'ja-JP':'en-US',viewport:{width,height:844},isMobile:width<768,hasTouch:width<768});
  const page=await context.newPage(),errors=[];page.on('pageerror',e=>errors.push(e.message));
  const files=new Map([['/geoputer',{directory:true}],['/geoputer/logs',{directory:true}],['/geoputer/export',{directory:true}],['/geoputer/dataset',{directory:true}],['/geoputer/export/example.gpx',{body:'GPX DATA'}],['/dataset',{directory:true}],['/dataset/01',{directory:true}],['/dataset/01/dataset.ini',{body:'[dataset]\nversion=1\n'}],['/notes.txt',{body:'sample\n'}],['/binary.glc',{body:'BINARY'}],['/とても長い名前の日本語テキストファイルの表示状態を確認.txt',{body:'text'}]]);
  for(let i=0;i<21;++i)files.set('/extra-'+i+'.txt',{body:'page'});
  const calls=[];let writes=0,exited=false,releaseUpload=null,holdUpload=false,sdAvailable=true;
  await page.route('http://192.168.4.1/**',async route=>{
   const req=route.request(),url=new URL(req.url()),target=url.searchParams.get('path');calls.push(url.pathname);
   if(url.pathname==='/')return route.fulfill({contentType:'text/html',body:html});
   if(url.pathname==='/favicon.ico')return route.fulfill({status:204,body:''});
   if(url.pathname==='/api/status')return json(route,200,{...status,usable:sdAvailable,sd:sdAvailable?'MOUNTED':'NO CARD'});
   if(url.pathname==='/api/list'){
    const prefix=target==='/'?'/':target+'/',entries=[];
    for(const [name,entry]of files)if(name.startsWith(prefix)&&!name.slice(prefix.length).includes('/'))entries.push({name:name.slice(prefix.length),directory:!!entry.directory,size:entry.body?.length||0,date:23902,time:123});
    const offset=Number(url.searchParams.get('offset')||0);return json(route,200,{entries:entries.slice(offset,offset+20),more:entries.length>offset+20});
   }
   if(url.pathname==='/api/download'){assert.equal(url.searchParams.get('session'),'token');assert(files.has(target));return route.fulfill({headers:{'Content-Disposition':'attachment; filename=\"'+target.split('/').pop()+'\"','Content-Type':'application/octet-stream'},body:files.get(target).body});}
   if(url.pathname==='/api/text')return route.fulfill({contentType:'text/plain; charset=utf-8',headers:{'X-File-Version':'123456789abcdef0'},body:files.get(target).body});
   if(url.pathname==='/api/info')return json(route,200,{exists:files.has(target),directory:!!files.get(target)?.directory});
   assert.equal(req.headers()['x-session'],'token');const dest=decodeURIComponent(req.headers()['x-path']||'');
   if(url.pathname==='/api/mkdir')files.set(dest,{directory:true});
   else if(url.pathname==='/api/upload'||url.pathname==='/api/save'){
    assert.equal(req.headers()['content-type'],'application/octet-stream');
    if(url.pathname==='/api/save')assert.equal(req.headers()['x-version'],'123456789abcdef0');
    if(holdUpload)await new Promise(resolve=>{releaseUpload=resolve;});
    writes++;files.set(dest,{body:req.postDataBuffer().toString('utf8')});
   }else if(url.pathname==='/api/delete'){for(const key of files.keys())if(key===dest||key.startsWith(dest+'/'))files.delete(key);}
   else if(url.pathname==='/api/exit')exited=true;
   else return json(route,404,{error:'Unknown operation'});
   return json(route,200,{ok:true});
  });
  await page.goto('http://192.168.4.1/');await page.getByText(l.ready,{exact:true}).waitFor();await idle(page);
  assert.equal(await page.locator('html').getAttribute('lang'),language);
  assert.equal(await page.locator('meta[name="format-detection"]').getAttribute('content'),'telephone=no');
  assert(await page.locator('#filesPanel').isVisible());assert(await page.locator('#infoPanel').isHidden());
  assert.equal(calls.filter(x=>x==='/api/list').length,1,'file manager loads the root on entry');
  await page.locator('#tabInfo').click();assert((await page.locator('#statusValues').innerText()).includes(l.mode));
  const alertVolume=page.locator('#statusValues').getByText(l.alertVolume,{exact:true});
  assert.equal(await alertVolume.locator('xpath=following-sibling::dd[1]').innerText(),'2');
  assert.deepEqual(await page.evaluate(()=>Object.keys(messages.ja).sort()),await page.evaluate(()=>Object.keys(messages.en).sort()),'translation key coverage');
  const beforePlaceholder=calls.length;await page.locator('#tabDatasets').click();
  await page.getByText(l.soon,{exact:true}).waitFor();assert.equal(calls.length,beforePlaceholder,'placeholder makes no requests');assert.equal(await page.locator('#datasetsPanel button').count(),0);
  await noOverflow(page,`${language} ${width} info/placeholder overflow`);
  await page.locator('#tabFiles').click();await page.locator('#entries .entry').first().waitFor();await idle(page);
  const entry=name=>page.locator('#entries .entry').filter({has:page.getByText(name,{exact:true})});
  const actions=row=>row.getByRole('button',{name:l.actions,exact:true});
  assert.equal(await actions(entry('▸ geoputer')).count(),0,'application root has no actions');
  assert.equal(await page.getByRole('button',{name:l.remove,exact:true}).count(),0,'delete is hidden on initial display');
  const binary=entry('binary.glc'),notes=entry('notes.txt');
  const directLink=binary.getByRole('link',{name:l.download,exact:true});
  const rowBox=await binary.boundingBox(),downloadBox=await directLink.boundingBox(),toggleBox=await actions(binary).boundingBox();
  assert(downloadBox.x+downloadBox.width+16<=toggleBox.x,'download and actions have separate touch targets');
  assert(Math.abs(toggleBox.x+toggleBox.width-rowBox.x-rowBox.width)<1,'actions align with the right edge');
  await actions(binary).click();
  assert.equal(await binary.getByRole('button',{name:l.edit,exact:true}).count(),0,'binary has no preview');
  assert(await binary.getByRole('button',{name:l.remove,exact:true}).isVisible());
  const menuBox=await binary.locator('.entry-options').boundingBox(),openToggleBox=await actions(binary).boundingBox();
  assert(menuBox.y>=openToggleBox.y+openToggleBox.height,'actions expand below the row controls');
  assert(Math.abs(menuBox.x+menuBox.width-rowBox.x-rowBox.width)<1,'action panel aligns with the right edge');
  await actions(notes).click();
  assert.equal(await actions(binary).getAttribute('aria-expanded'),'false');
  assert(await notes.getByRole('button',{name:l.edit,exact:true}).isVisible());
  await noOverflow(page,`${language} ${width} expanded file actions overflow`);
  await actions(notes).click();
  assert.equal(await actions(notes).getAttribute('aria-expanded'),'false');
  const folder=entry('▸ dataset');
  await actions(folder).click();
  assert(await folder.getByRole('button',{name:l.remove,exact:true}).isVisible());
  assert.equal(await folder.getByRole('link',{name:l.download,exact:true}).count(),0);
  await actions(folder).click();
  assert.equal(await directLink.getAttribute('download'),'binary.glc');assert.equal(new URL(await directLink.getAttribute('href'),'http://192.168.4.1').searchParams.get('session'),'token');
  assert.equal(await page.locator('#quickRoot, #parent, #refresh').count(),0,'redundant navigation and file refresh controls are absent');
  await page.locator('#quickExport').click();await page.locator('#breadcrumbs strong').getByText('export',{exact:true}).waitFor();assert(await page.getByText('example.gpx',{exact:true}).isVisible());assert.equal(await page.locator('#quickExport').getAttribute('aria-current'),'location');
  const crumbsBox=await page.locator('#breadcrumbs').boundingBox(),uploadBox=await page.locator('#upload').boundingBox();assert(uploadBox.y>=crumbsBox.y+crumbsBox.height,'file commands follow the current folder');
  await page.locator('#breadcrumbs').getByRole('button',{name:'SD',exact:true}).click();await page.locator('#breadcrumbs strong').getByText('SD',{exact:true}).waitFor();
  await noOverflow(page,`${language} ${width} file list overflow`);
  await page.screenshot({path:path.join(screenshots,`files-${language}-${width}.png`),fullPage:true});
  await page.locator('#next').click();await page.waitForFunction(value=>document.getElementById('page').textContent===value,l.page(2));
  await page.locator('#prev').click();await page.waitForFunction(value=>document.getElementById('page').textContent===value,l.page(1));
  await actions(notes).click();
  await notes.getByRole('button',{name:l.edit,exact:true}).click();await page.locator('#editor[open]').waitFor();await idle(page);
  assert(await page.locator('#save').isDisabled());
  const saveBox=await page.locator('#save').boundingBox(),textBox=await page.locator('#text').boundingBox();assert(saveBox.y<textBox.y&&saveBox.y+saveBox.height<844,'editor actions visible above text');
  await page.locator('#text').fill('edited 日本語\n');await page.locator('#save').click();await page.locator('#dirty').filter({hasText:l.saved}).waitFor();assert.equal(files.get('/notes.txt').body,'edited 日本語\n');await page.waitForFunction(()=>document.getElementById('save').disabled);
  await page.locator('#text').fill('unsaved');await page.locator('#closeEditor').click();await page.locator('#question[open]').waitFor();await page.locator('#questionCancel').click();assert(await page.locator('#editor').isVisible());assert.equal(await page.locator('#text').inputValue(),'unsaved');
  await page.locator('#text').fill('edited 日本語\n');await page.locator('#closeEditor').click();await page.locator('#editor').waitFor({state:'hidden'});await idle(page);
  await page.locator('#mkdir').click();await page.locator('#questionInput').fill('追加フォルダー');await page.locator('#questionOk').click();await idle(page);assert(files.has('/追加フォルダー'));
  await page.getByRole('button',{name:'▸ dataset',exact:true}).click();await page.getByRole('button',{name:'▸ 01',exact:true}).click();await page.locator('#breadcrumbs strong').getByText('01',{exact:true}).waitFor();await idle(page);
  await page.locator('#breadcrumbs').getByRole('button',{name:'dataset',exact:true}).click();await page.locator('#breadcrumbs strong').getByText('dataset',{exact:true}).waitFor();
  await page.getByRole('button',{name:'▸ 01',exact:true}).click();await page.locator('#breadcrumbs strong').getByText('01',{exact:true}).waitFor();
  const beforeSwitch=calls.length;await page.locator('#tabInfo').click();await page.locator('#tabDatasets').click();await page.locator('#tabFiles').click();assert.equal(calls.length,beforeSwitch,'switching cached panels does not re-read SD');assert.equal(await page.locator('#breadcrumbs strong').innerText(),'01');
  await page.locator('#file').setInputFiles({name:'upload.txt',mimeType:'text/plain',buffer:Buffer.from('file upload\n')});await page.getByText('upload.txt',{exact:true}).waitFor();await idle(page);assert.equal(files.get('/dataset/01/upload.txt').body,'file upload\n');
  await page.locator('#file').setInputFiles({name:'upload.txt',mimeType:'text/plain',buffer:Buffer.from('replaced\n')});await page.getByText(l.replace,{exact:true}).waitFor();await page.locator('#questionOk').click();await idle(page);await page.getByText(l.ready,{exact:true}).waitFor();assert.equal(files.get('/dataset/01/upload.txt').body,'replaced\n');
  await actions(entry('upload.txt')).click();
  await entry('upload.txt').getByRole('button',{name:l.remove,exact:true}).click();await page.locator('#questionCancel').click();assert(files.has('/dataset/01/upload.txt'));
  holdUpload=true;await page.locator('#file').setInputFiles({name:'held.txt',mimeType:'text/plain',buffer:Buffer.from('held\n')});await page.waitForFunction(()=>!document.getElementById('transfer').hidden);
  assert(await page.locator('#tabInfo').isDisabled());assert(await page.locator('#tabDatasets').isDisabled());assert(await page.locator('#quickLogs').isDisabled());assert(await page.locator('#language').isDisabled());
  while(!releaseUpload)await new Promise(resolve=>setTimeout(resolve,10));releaseUpload();await page.getByText('held.txt',{exact:true}).waitFor();await idle(page);holdUpload=false;
  await actions(entry('held.txt')).click();
  await entry('held.txt').getByRole('button',{name:l.remove,exact:true}).click();await page.locator('#questionOk').click();await idle(page);assert(!files.has('/dataset/01/held.txt'));
  await page.locator('#tabInfo').click();await page.locator('#refreshInfo').click();await idle(page);assert((await page.locator('#statusValues').innerText()).includes(l.mode));
  sdAvailable=false;await page.locator('#refreshInfo').click();await idle(page);await page.locator('#tabFiles').click();assert(await page.locator('#upload').isDisabled());for(const button of await page.locator('#entries button').all())assert(await button.isDisabled(),'cached file actions must be disabled when SD is unavailable');await page.locator('#tabInfo').click();sdAvailable=true;await page.locator('#refreshInfo').click();await idle(page);
  await page.locator('#exit').click();await page.locator('#questionOk').click();await page.getByText(l.restarting,{exact:true}).waitFor();assert(exited);assert.equal(writes,4);assert.deepEqual(errors,[]);
  console.log(`PASS ${language} ${width}px: file-first layout, quick folders, right-aligned actions, binary download, info, placeholder, text save/dirty cancel, pagination, folders, upload/replace, delete, busy navigation, refresh and exit`);await context.close();
 }
 // Language changes are local to the browser, survive reload, and retain the file view.
 for(const stored of [null,'broken','en']){
  const context=await browser.newContext({locale:'ja-JP',viewport:{width:390,height:844}});await context.addInitScript(value=>{if(!sessionStorage.getItem('seeded')){if(value!==null)localStorage.setItem('rgp.web.language',value);sessionStorage.setItem('seeded','1');}},stored);
  const page=await context.newPage();let requests=0;
  await page.route('http://192.168.4.1/**',route=>{const url=new URL(route.request().url());if(url.pathname==='/')return route.fulfill({contentType:'text/html',body:html});if(url.pathname==='/api/status'){requests++;return json(route,200,status);}if(url.pathname==='/api/list'){requests++;return json(route,200,{entries:[],more:false});}return route.fulfill({status:204,body:''});});
  await page.goto('http://192.168.4.1/');await idle(page);const expected=stored==='en'?'en':'ja';assert.equal(await page.locator('html').getAttribute('lang'),expected);
  await page.locator('#tabFiles').click();await idle(page);const before=requests;await page.locator('#language').selectOption(expected==='ja'?'en':'ja');assert.equal(requests,before,'translation makes no API requests');assert(await page.locator('#filesPanel').isVisible());
  const selected=expected==='ja'?'en':'ja';await page.reload();await idle(page);assert.equal(await page.locator('html').getAttribute('lang'),selected);console.log(`PASS browser language preference ${stored}: valid fallback, local switching and persistence`);await context.close();
 }
 for(const locale of ['en-US','fr-FR','ja-JP']){
  const language=locale==='ja-JP'?'ja':'en',l=labels[language];const context=await browser.newContext({locale,viewport:{width:320,height:844}});
  await context.addInitScript(()=>{Storage.prototype.getItem=()=>{throw Error('storage blocked');};Storage.prototype.setItem=()=>{throw Error('storage blocked');};});const page=await context.newPage(),errors=[];page.on('pageerror',e=>errors.push(e.message));
  await page.route('http://192.168.4.1/**',route=>new URL(route.request().url()).pathname==='/'?route.fulfill({contentType:'text/html',body:html}):json(route,200,{...status,usable:false,sd:'NO CARD',notice:''}));
  await page.goto('http://192.168.4.1/');await page.getByText(l.noSd,{exact:true}).waitFor();await idle(page);assert.equal(await page.locator('html').getAttribute('lang'),language);await page.locator('#tabFiles').click();assert(await page.locator('#upload').isDisabled());await page.locator('#tabDatasets').click();await page.getByText(l.soon,{exact:true}).waitFor();
  await page.locator('#language').selectOption(language==='ja'?'en':'ja');await noOverflow(page,'blocked storage / absent SD');assert.deepEqual(errors,[]);console.log(`PASS ${locale}: absent SD, unsupported-locale fallback and blocked browser storage`);await context.close();
 }
 // Playwright routes do not intercept anchor downloads in this browser build.
 // Serve the production HTML over local HTTP to verify the actual save link
 // for the formats users export from GPS logs.
 const exportNames=['track.gps.dat.gpx','track.gps.dat.kml','track.gps.dat.csv'];
 let requestedExport='';
 const downloadServer=http.createServer((req,res)=>{
  const pathname=new URL(req.url,'http://localhost').pathname;
  if(pathname==='/'){res.writeHead(200,{'Content-Type':'text/html; charset=utf-8'});res.end(html);}
  else if(pathname==='/api/status'){res.writeHead(200,{'Content-Type':'application/json'});res.end(JSON.stringify(status));}
  else if(pathname==='/api/list'){res.writeHead(200,{'Content-Type':'application/json'});res.end(JSON.stringify({entries:exportNames.map(name=>({name,directory:false,size:Buffer.byteLength('DATA '+name),date:0,time:0})),more:false}));}
  else if(pathname==='/api/download'){
   const query=new URL(req.url,'http://localhost').searchParams;
   if(query.get('session')!==status.session){res.writeHead(403);res.end();return;}
   requestedExport=query.get('path')?.split('/').pop();
   if(!exportNames.includes(requestedExport)){res.writeHead(400);res.end();return;}
   const body=Buffer.from('DATA '+requestedExport);
   res.writeHead(200,{'Content-Type':'application/octet-stream','Content-Disposition':`attachment; filename="${requestedExport}"`,'Content-Length':body.length});res.end(body);
  }
  else{res.writeHead(404);res.end();}
 });
 await new Promise(resolve=>downloadServer.listen(0,'127.0.0.1',resolve));
 try{
  const context=await browser.newContext(),page=await context.newPage();
  await page.goto('http://127.0.0.1:'+downloadServer.address().port+'/');await page.getByText(labels.en.ready,{exact:true}).waitFor();
  for(const name of exportNames){
   const row=page.locator('#entries li').filter({hasText:name});
   const link=row.getByRole('link',{name:labels.en.download,exact:true});assert.equal(await link.getAttribute('download'),name);
   const transfer=page.waitForEvent('download');await link.click();const downloaded=await transfer;
   assert.equal(downloaded.suggestedFilename(),name);
   assert.equal(fs.readFileSync(await downloaded.path(),'utf8'),'DATA '+name);
  }
  console.log('PASS real HTTP download links: browser saves streamed GPX, KML and CSV files');await context.close();
 }finally{downloadServer.close();}
 await browser.close();console.log('Screenshots: '+screenshots);
})().catch(e=>{console.error(e);process.exit(1)});
