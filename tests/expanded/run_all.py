import subprocess,sys
from pathlib import Path
HERE=Path(__file__).resolve().parent
SCRIPTS=[f"test_{i:02d}_{name}.py" for i,name in enumerate(
 ["input_validation","outlier_detection","normalization","window_boundaries",
  "outlier_correction","worker_management","large_transfer","failure_handling"],1)]
def main():
 if len(sys.argv)!=2:
  print("Usage: python3 tests/expanded/run_all.py ./os_project2"); return 2
 exe=str(Path(sys.argv[1]).resolve())
 for script in SCRIPTS:
  print(f"\n========== {script} ==========",flush=True)
  r=subprocess.run([sys.executable,str(HERE/script),exe],cwd=HERE.parents[1],timeout=180)
  if r.returncode:
   print(f"[FAIL] {script}"); return r.returncode
 print("\n========== ALL 8 GROUPS PASSED =========="); return 0
if __name__=="__main__": raise SystemExit(main())
