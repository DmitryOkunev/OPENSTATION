"""Refresh runtime file hashes; manifest is the source of tool definitions."""
import hashlib,json,re
from pathlib import Path
p=Path(__file__).resolve().parent
m=json.loads((p/'plugin.json').read_text(encoding='utf-8'))
runner=p/'run.sh'
revision=hashlib.sha256((p/'plugin.jar').read_bytes()).hexdigest()[:16]
runner_src=runner.read_text(encoding='utf-8')
with open(runner,'w',encoding='utf-8',newline='\n') as f:
    f.write(re.sub(r'openstation\.ma\.[0-9a-f]+','openstation.ma.'+revision,runner_src))
m['files']=[{'path':f,'sha256':hashlib.sha256((p/f).read_bytes()).hexdigest()} for f in ('run.sh','duck.sh','plugin.jar','worker-client')]
with open(p/'plugin.json','w',encoding='utf-8',newline='\n') as f:
    f.write(json.dumps(m,ensure_ascii=False,indent=2)+'\n')
