from pathlib import Path
import tempfile
from common import invoke
def main(exe):
 with tempfile.TemporaryDirectory() as d:
  wd=Path(d); inp=wd/"in.txt"; out=wd/"output.txt"; sentinel="PREVIOUS_OUTPUT_MUST_SURVIVE\n"
  out.write_text(sentinel,encoding="ascii")
  inp.write_text("1 2 invalid 4\n",encoding="ascii")
  assert invoke(exe,wd,inp,10,2).returncode!=0
  assert out.read_text(encoding="ascii")==sentinel
  for w,c in ((1,1),(44101,1),(10,0),(10,5),(-2,1)):
   assert invoke(exe,wd,inp,w,c).returncode!=0,(w,c)
  assert not list(wd.glob("output.txt.tmp.*"))
 print("[PASS] previous output preserved after invalid input")
 print("[PASS] invalid W/C arguments rejected")
 print("[PASS] temporary output cleanup")
 print("GROUP 8: PASS")
if __name__=="__main__":
 import sys; main(sys.argv[1])
