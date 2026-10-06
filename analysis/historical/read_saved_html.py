from pathlib import Path
import sys
sys.stdout.reconfigure(encoding="utf-8")
from html.parser import HTMLParser
class Text(HTMLParser):
 def __init__(self):super().__init__();self.skip=0;self.lines=[]
 def handle_starttag(self,tag,attrs):
  if tag in ['script','style']:self.skip+=1
 def handle_endtag(self,tag):
  if tag in ['script','style']:self.skip=max(0,self.skip-1)
 def handle_data(self,data):
  if not self.skip and data.strip():self.lines.append(data.strip())
p=Path(r'C:/Users/nako2/Desktop/GigabeatSInfo _ Main _ Wiki.html')
s=Text();s.feed(p.read_text(encoding='utf-8'));t='\n'.join(s.lines)
Path('analysis/historical/GigabeatSInfo_saved.txt').write_text(t,encoding='utf-8');print(t)
