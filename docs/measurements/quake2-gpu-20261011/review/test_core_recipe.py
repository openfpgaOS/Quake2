"""Test only recipe orchestration with mocked Quartus, never FPGA timing."""
import importlib.util,json,sys,tempfile,unittest
from pathlib import Path
from unittest.mock import patch
spec=importlib.util.spec_from_file_location('recipe','/home/alberto/Repos/Quake2/tools/build_quake2_gpu_core.py')
recipe=importlib.util.module_from_spec(spec);spec.loader.exec_module(recipe)
class RecipeTest(unittest.TestCase):
 def exercise(self,fail):
  with tempfile.TemporaryDirectory(prefix='q2-recipe-test-') as tmp:
   out=Path(tmp);project=out/'project';(project/'output_files').mkdir(parents=True)
   raw=bytes([0,1,0x81,0x96,255]);(project/'output_files/ap_core.rbf').write_bytes(raw)
   receipt={'returncodes':{},'timing_passed':False,'deployed':False,'commands':[]};calls=[]
   def run(command,**kwargs):
    from types import SimpleNamespace
    calls.append(command)
    return SimpleNamespace(returncode=1 if fail and '-t' in command else 0,stdout='Quartus Prime Version 25.1std.0 Build 1129')
   with patch.object(recipe,'prepare',return_value=(project,receipt)),patch.object(recipe.subprocess,'run',side_effect=run),patch.object(sys,'argv',['recipe','ignored',str(out)]):
    status=recipe.main()
   saved=json.loads((out/'build-receipt.json').read_text())
   self.assertEqual(status,1 if fail else 0);self.assertEqual(saved['timing_passed'],not fail);self.assertFalse(saved['deployed'])
   artifact=out/'os30.rbf_r';self.assertEqual(artifact.exists(),not fail)
   self.assertEqual([Path(x[0]).name for x in calls],['quartus_sh','quartus_map','quartus_fit','quartus_asm','quartus_sta','quartus_sta'])
   if not fail:self.assertEqual(artifact.read_bytes(),bytes([0,128,129,105,255]))
 def test_timing_failure_blocks_artifact(self):self.exercise(True)
 def test_pass_reverses_each_byte(self):self.exercise(False)
if __name__=='__main__':unittest.main()
