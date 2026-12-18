"""api=2 packages: game events (game.<event> handlers), host.action.* and host.flag, and a package whose mod.json names
its script. The game side is tests/mods/game_stub.c: with MOD_TEST_GAME set it hands over two enemy.defeated and one
zone.entered event and prints the actions it gets."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
EXE=Path(os.environ.get('MOD_TEST_EXE',str(ROOT/'build/mod-test')))

COUNTER=("local kills=0\n"
         "return {init=function() end, shutdown=function() end, events={\n"
         " ['host.started']=function() end,\n"
         " ['game.enemy.defeated']=function(e) kills=kills+1; host.log('defeat '..e.name..' row '..e.row..' family '..e.family..' kind '..e.kind)\n"
         "  host.action.toast('kills '..kills)\n"
         "  if kills==2 then host.action.toast('two down'); host.action.give(3,1201,1); host.action.flag('badge',1) end end,\n"
         " ['game.zone.entered']=function(e) host.log('zone '..e.zone..' from '..e.from) end}}\n")

class GameEvents(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)/'mods'; self.root.mkdir()
    def run_host(self,game=True):
        env=dict(os.environ)
        if game: env['MOD_TEST_GAME']=game if isinstance(game,str) else '1'
        p=subprocess.run([str(EXE),str(self.root)],capture_output=True,text=True,timeout=5,env=env)
        self.assertEqual(p.returncode,0,p.stdout+p.stderr); self.assertEqual(p.stderr,'')
        for line in p.stdout.splitlines():
            if ' closed ' in line: self.assertIn('bytes=0 callbacks=0',line)
        return p.stdout
    def package(self,id,text,api='2'):
        d=self.root/id; d.mkdir()
        (d/'mod.ini').write_text(f'id={id}\napi={api}\nlanguage=lua55-basic-v1\nversion=0.1.0\n',encoding='utf-8')
        (d/'main.lua').write_text(text,encoding='utf-8')
    def enable(self,*ids): (self.root/'enabled.txt').write_text('\n'.join(ids)+'\n',encoding='utf-8')

    def test_events_and_actions(self):
        self.package('hunter',COUNTER); self.enable('hunter')
        out=self.run_host()
        self.assertIn('defeat enemy.defeated row 2021 family 610 kind 610',out)
        self.assertIn('zone 1501 from 0',out)
        self.assertIn('defeat enemy.defeated row 2022 family 610 kind 610',out)
        self.assertLess(out.index('row 2021'),out.index('zone 1501'))   # in the order they happened
        self.assertIn('game: hunter toast kills 1',out)
        self.assertIn('game: hunter toast kills 2',out)
        for s in ['game: hunter toast two down','game: hunter give 3 1201 1','game: hunter flag badge = 1']: self.assertIn(s,out)
        self.assertNotIn(' error',out)

    def test_no_events_without_the_game(self):
        self.package('hunter',COUNTER); self.enable('hunter')
        out=self.run_host(game=False)
        self.assertNotIn('defeat',out); self.assertIn('hunter',out)

    def test_api_1_gets_neither_events_nor_actions(self):
        self.package('old',COUNTER,api='1'); self.enable('old')
        out=self.run_host()
        self.assertIn('unsupported event name',out)   # game.* is api=2's
        self.package('old2',"return {init=function() host.log('action is '..type(host.action)..', api '..host.api) end, shutdown=function() end, events={['host.started']=function() end}}",api='1')
        self.enable('old2'); out=self.run_host()
        self.assertIn('action is nil, api 1',out)

    def test_bad_calls_fail_the_package_not_the_host(self):
        self.package('bad',"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,"
                           " ['game.enemy.defeated']=function(e) host.action.toast('') end}}")
        self.package('good',COUNTER); self.enable('bad','good')
        out=self.run_host()
        self.assertIn('a toast is 1 to 95 bytes of text',out)
        self.assertIn('game: good toast kills 1',out)   # the other package goes on
        self.package('neg',"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,"
                           " ['game.enemy.defeated']=function(e) host.action.give(3,-1,1) end}}")
        self.enable('neg'); out=self.run_host()
        self.assertIn('a whole number from 0 to 4294967295',out)

    def test_a_data_mod_left_out_sleeps(self):
        for id in ('refused','reef'):
            d=self.root/id; d.mkdir()
            (d/'mod.json').write_text('{"script": "main.lua"}',encoding='utf-8'); (d/'main.lua').write_text(COUNTER,encoding='utf-8')
        self.enable('refused','reef'); out=self.run_host()
        self.assertIn('game: reef toast kills 2',out)
        self.assertNotIn('game: refused',out); self.assertNotIn('refused log',out)

    def test_a_mod_stopped_in_a_game_event_is_back_after_a_load(self):
        # the user's rule (2026-12-15): the game's outcome stays vanilla, the Mods tab says why, and the mod is off
        # until the next save load; past the step budget counts the same as an error
        self.package('shaky',"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,"
                             " ['game.enemy.defeated']=function(e) host.log('row '..e.row); if e.row==1 then while true do end end end}}")
        self.package('steady',"return {init=function() end, shutdown=function() end, events={['host.started']=function() end,"
                              " ['game.enemy.defeated']=function(e) host.log('row '..e.row) end}}")
        self.enable('shaky','steady'); out=self.run_host('fault')
        self.assertIn('shaky error game',out)
        self.assertNotIn('shaky log game: row 2',out)   # off after its fault
        self.assertIn('steady log game: row 2',out)    # the other mod carries on
        self.assertIn('shaky back after a save load',out)
        self.assertIn('shaky log game: row 3',out)
        self.assertLess(out.index('shaky back after a save load'),out.index('shaky log game: row 3'))

    def test_reads_its_own_state(self):
        self.package('reader',"return {init=function() host.log('flag '..tostring(host.flag('badge'))..' '..tostring(host.flag('none'))"
                              "..' value '..tostring(host.value('kills'))..' '..tostring(host.value('none'))) end,"
                              " shutdown=function() end, events={['host.started']=function() end}}")
        self.enable('reader'); out=self.run_host()
        self.assertIn('flag 7 nil value 3 nil',out)

    def test_mod_json_names_the_script(self):
        d=self.root/'reef'; d.mkdir()
        (d/'mod.json').write_text('{"id": "reef", "version": "2", "name": "Reef hunters", "script": "logic.lua",'
                                  ' "flags": [{"name": "badge", "type": 1}]}',encoding='utf-8')
        (d/'logic.lua').write_text(COUNTER,encoding='utf-8'); self.enable('reef')
        out=self.run_host()
        self.assertIn('game: reef toast kills 2',out)
        self.assertIn('2.0.0',out)   # a bare version number reads as N.0.0
        for text,why in [('{"id": "other", "script": "logic.lua"}','id'),('{"script": "../x.lua"}','path'),('{"script": "logic.txt"}','not lua'),
                         ('{"version": "1"}','no script'),('{"script": "logic.lua", "api": 3}','api')]:
            (d/'mod.json').write_text(text,encoding='utf-8')
            out=self.run_host()
            self.assertIn('no mod.ini, and no mod.json naming a .lua script',out,why)
            self.assertNotIn('game: reef',out,why)

if __name__=='__main__': unittest.main()
