"""Render production screens and verify the common SD access overlay."""
from pathlib import Path
import argparse,os,re,subprocess,sys,tempfile
r=Path(__file__).resolve().parents[1];sys.path.insert(0,str(r/'tools'))
from ui_preview_support import ADAPTER,M5GFX,panel_cpp_sources
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path);p.add_argument('--usb-activity',action='store_true',help='Run only USB activity and SD availability checks');a=p.parse_args()
ui=r/'application/task/ui'
sources=[ui/f'{n}.cpp' for n in ('PixelFont','LicenseText','Shinonome')]
sources.extend(sorted(ui.glob('GpsUiRenderer*.cpp')))
sources.extend(sorted(ui.glob('GpsUiModel*.cpp')))
sources.extend(panel_cpp_sources())
text=''.join(s.read_text() for s in sources)+(r/'application/task/ui/UiCanvas.h').read_text()+(ui/'ScreenPainter.h').read_text()+(r/'tests/status_icon_render_tests.cpp').read_text()
enums=(M5GFX/'v1/misc/enum.hpp').read_text();colors=[]
for n in sorted(set(re.findall(r'\bTFT_[A-Z]+\b',text))):
 value=re.search(rf'\b{n}\s*=\s*(0x[0-9A-Fa-f]+)',enums)[1];colors.append(f'inline constexpr uint16_t {n}={value};')
with tempfile.TemporaryDirectory(prefix='rgp-status-icons-') as folder:
 work=Path(folder);(work/'M5GFX.h').write_text(ADAPTER+'\n'+'\n'.join(colors));exe=work/'render'
 sanitizer=['-fsanitize=address,undefined','-no-pie'] if os.environ.get('GEOPUTER_LSAN')=='1' else ['-fsanitize=undefined']
 subprocess.run(['g++','-std=c++17','-O1','-Wall','-Wextra','-Werror','-pedantic','-fno-access-control',*sanitizer,'-fno-sanitize-recover=all',
 '-I'+str(work),'-I'+str(r/'application'),'-I'+str(r/'tests/support/gps-control'),'-I'+str(r/'tests/support'),'-I'+str(M5GFX/'Fonts'),str(r/'tests/status_icon_render_tests.cpp'),*map(str,sources),str(r/'application/Settings.cpp'),'-o',str(exe)],check=True,timeout=180)
 subprocess.run([str(exe)]+(["--usb-activity"] if a.usb_activity else []),check=True,timeout=60)
 if a.output:
  from PIL import Image
  import io
  a.output.mkdir(parents=True,exist_ok=True)
  for screen in ('live','map','gps','logs','settings','usb','alert-live','notice-live','notice-map','notice-gps','notice-logs','notice-live-ja','notice-map-ja','notice-gps-ja','notice-logs-ja'):
   for active in (0,1):
    picture=Image.open(io.BytesIO(subprocess.check_output([str(exe),screen,str(active)]))).convert('RGB')
    stem=f'{screen}-sd-'+('active' if active else 'idle');picture.save(a.output/(stem+'.png'))
    picture.resize((960,540),getattr(Image,"Resampling",Image).NEAREST).save(a.output/(stem+'-preview.png'))
