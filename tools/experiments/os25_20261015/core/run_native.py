import os,sys
from pathlib import Path
BASE=Path(__file__).resolve().parent
sys.path.insert(0,str(BASE/'source/tools'))
import sweep_target_matrix as driver
def native(out,target,cwd,command):
    if target!='pocket': raise ValueError(target)
    return ['bash','-c','cd "$1"; shift; exec "$@"','os25-native',str(cwd),*command]
driver.docker=native
sys.argv=[sys.argv[0],'--output',str(BASE/'sweep'),'--target','pocket','--variant','os25','--seeds','20','21','22','--jobs','1','--processors','4']
driver.main()
