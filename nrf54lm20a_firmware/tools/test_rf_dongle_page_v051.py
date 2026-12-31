"""Fake HID protocol, paired stop, and multi-round performance regression tests."""
import csv
import struct
import tempfile
import threading
import unittest
from pathlib import Path
from test_rf_dongle_page_v049 import FakeHID,Clock,bits,ptx,prx
from rf_dongle_page_v051 import (KEYBOARD,DONGLE,RFSession,settings,compare,synchronized_test,
    validate_performance,rssi_summary,test_plan,SWEEPS,result_row,aggregate,run_series,export_csv,setting_results)

def hist(ok=(0,0,0,0,0),fail=(0,0,0,0,0),elapsed=0):
    return b'PTH3'+struct.pack('<10H2I',*ok,*fail,elapsed,1)
def rssi(n=0,lo=0,hi=0,total=0,squares=0,elapsed=0):
    return b'RFD3'+struct.pack('<I3i3I',n,lo,hi,total,squares,elapsed,1)
def diag():
    return b'PTD2'+struct.pack('<IIi',0,0,0)+bytes(16)
def busy(values=(0,0,0,0,0,0,0)):
    return b"PBR4"+struct.pack("<7I",*values)
def pair():
    k=[ptx(),hist(),busy(),ptx(1),ptx(3,1000,2,998),diag(),
       hist((0,0,0,2,0),(0,0,0,998,0),12000),busy((2,2,0,1,1,0,0))]
    k += [bits(b'PBM2',i,{0,1}) for i in range(5)]
    d=[prx(False),rssi(),prx(True),prx(True,3),prx(False,3),
       rssi(3,-60,-40,-150,7700,12500)]
    d += [bits(b'RBM2',i,{0,2,3}) for i in range(5)]
    return FakeHID(k,d)

class TestPerf(unittest.TestCase):
    def test_paired_order_and_extensions(self):
        f=pair();c=Clock();updates=[]
        result=synchronized_test(c,lambda *x:updates.append(x),settings(40,2,0,0),hid_module=f,clock=c.now)
        self.assertIn('Complete',result)
        self.assertEqual([(x[0],x[1]) for x in f.commands[:7]],
            [(KEYBOARD,0),(DONGLE,0),(KEYBOARD,5),(KEYBOARD,6),(DONGLE,4),(DONGLE,1),(KEYBOARD,1)])
        t,r,d,comp=updates[-1]
        self.assertEqual(d['rssi_n'],3);self.assertEqual(d['busy_recovered'],2)
        self.assertEqual(d['ok_hist'],(0,0,0,2,0))
        self.assertEqual(comp['rx_only'],2)
        self.assertEqual(len(f.closes),2)
        self.assertEqual(f.replies,{KEYBOARD:[],DONGLE:[]})

    def test_old_firmware_no_start(self):
        f=FakeHID([ptx(),b''],[prx(False)])
        c=Clock()
        with self.assertRaises(RuntimeError):
            synchronized_test(c,lambda *x:None,settings(40,2,0,0),hid_module=f,clock=c.now)
        self.assertFalse(any(x[1]==1 for x in f.commands))

    def test_start_lost_stops_both(self):
        f=FakeHID([ptx(),hist(),busy(),b'',ptx(4)],[prx(False),rssi(),prx(True),prx(False)])
        c=Clock()
        with self.assertRaises(RuntimeError):
            synchronized_test(c,lambda *x:None,settings(40,2,0,0),hid_module=f,clock=c.now)
        self.assertIn((KEYBOARD,2,b'\0'*4),f.commands)
        self.assertIn((DONGLE,2,b'\0'*4),f.commands)

    def test_early_prx_stop_invalidates(self):
        f=FakeHID([ptx(),hist(),busy(),ptx(1),ptx(3,1000,2,998),ptx(4)],
                  [prx(False),rssi(),prx(True),prx(False),prx(False)])
        c=Clock()
        with self.assertRaisesRegex(RuntimeError,'PRX stopped'):
            synchronized_test(c,lambda *x:None,settings(40,2,0,0),hid_module=f,clock=c.now)
        self.assertIn((DONGLE,2,b'\0'*4),f.commands)

    def test_rssi_validation(self):
        f=FakeHID([], [rssi(2,-60,-40,-100,5200),rssi(2,-60,-40,-100,1)])
        with RFSession(DONGLE,f) as d:
            v=d.performance()
            self.assertEqual(rssi_summary(v['rssi_n'],v['rssi_sum'],v['rssi_squares']),(-50.0,10.0))
            with self.assertRaises(RuntimeError):d.performance()
        self.assertEqual(rssi_summary(0,0,0),(None,None))

    def test_plan(self):
        plan=test_plan(settings(40,2,0,0),100000,SWEEPS[3])
        self.assertEqual(len(plan),9);self.assertTrue(all(n==100 for _,n in plan))
        self.assertEqual(sum(n for _,n in plan),900)
        self.assertEqual({struct.unpack('<BBBb',c) for c,_ in plan},
                         {(ch,2,0,p) for ch in (2,40,80) for p in (-8,-4,0)})
        with self.assertRaises(ValueError):test_plan(settings(40,2,0,0),999,SWEEPS[0])

    def test_rows_series_and_csv(self):
        records=[];totals=[];progress=[]
        def runner(stop,update,cfg):
            ch,phy,noack,power=struct.unpack('<BBBb',cfg)
            t=dict(state=3,noack=bool(noack),sent=1000,ok=900,fail=100,attempts=1400,rc=0)
            r=dict(rx=950,dup=5,invalid=0,out_range=0)
            d=dict(ok_hist=(800,100,0,0,0),fail_hist=(0,0,0,100,0),slots=0,timeouts=0,power=power,
                   tx_ms=12000,rx_ms=12400,rssi_n=950,rssi_min=-50,rssi_max=-50,rssi_sum=-47500,rssi_squares=2375000)
            validate_performance(t,r,d)
            update(t,r,d,dict(rx_only=50,tx_only=0,neither=50,both=900))
            return 'Complete'
        def record(r,a):records.append(r);totals.append(a)
        end=run_series(threading.Event(),lambda *x:None,progress.append,record,
                       settings(40,2,0,0),10000,SWEEPS[1],'10',repeat=2,runner=runner)
        self.assertIn('60/60',end);self.assertEqual(len(records),60)
        self.assertEqual(totals[-1]['sent'],20000);self.assertEqual(totals[-1]['mean'],-50)
        self.assertEqual(records[0]['delivery_pct'],95);self.assertEqual(records[0]['ack_raw1_pct'],80)
        self.assertEqual(records[-1]['extra_attempts_raw'],400)
        self.assertEqual(len({r['series_id'] for r in records}),1)
        self.assertEqual(len(setting_results(records)),3)
        self.assertTrue(all(a['sent']==20000 for a in setting_results(records)))
        self.assertEqual(records[-1]['repeat_cycle'],2)
        with tempfile.TemporaryDirectory() as temp:
            path=Path(temp)/'test.csv'
            export_csv(path,records)
            with path.open(encoding='utf-8-sig') as f:
                actual=list(csv.DictReader(f))
            self.assertEqual(len(actual),60);self.assertEqual(actual[0]['requested_tx_dbm'],'-8')
            self.assertEqual(actual[-1]['distance_cm'],'10')

    def test_partial_stops_without_aggregation(self):
        rows=[]
        def runner(stop,update,cfg):
            t=dict(state=4,sent=2,ok=1,fail=0,attempts=1,rc=-125)
            r=dict(rx=1,dup=0,invalid=0,out_range=0)
            d=dict(ok_hist=(1,0,0,0,0),fail_hist=(0,0,0,0,0),slots=0,timeouts=0,power=0,
                   tx_ms=20,rx_ms=30,rssi_n=1,rssi_min=-40,rssi_max=-40,rssi_sum=-40,rssi_squares=1600)
            update(t,r,d,dict(rx_only=0,tx_only=0,neither=1,both=1))
            return 'Stopped'
        result=run_series(threading.Event(),lambda *x:None,lambda *x:None,lambda r,a:rows.append((r,a)),
                          settings(40,2,0,0),10000,SWEEPS[0],'',runner=runner)
        self.assertIn('Incomplete',result);self.assertEqual(len(rows),1)
        self.assertEqual(rows[0][0]['status'],'partial');self.assertEqual(rows[0][1]['sent'],0)
        self.assertEqual(rows[0][0]['unresolved'],1)

    def test_noack_no_ack_metrics(self):
        t=dict(state=3,sent=2,ok=2,fail=0,attempts=2,rc=0)
        r=dict(rx=1,dup=0,invalid=0,out_range=0)
        d=dict(ok_hist=(2,0,0,0,0),fail_hist=(0,0,0,0,0),slots=0,timeouts=0,power=0,
               tx_ms=20,rx_ms=30,rssi_n=1,rssi_min=-40,rssi_max=-40,rssi_sum=-40,rssi_squares=1600)
        row=result_row(settings(40,2,1,0),1,1000,'',t,r,d,dict(rx_only=0,tx_only=1,neither=0,both=1))
        self.assertNotIn('ack_pct',row);self.assertNotIn('ack_raw1_pct',row)
        self.assertEqual(row['delivery_pct'],50)

    def test_busy_validation_and_old_version(self):
        f=FakeHID([busy((1,1,0,1,0,0,0)),busy((1,1,1,1,0,0,0)),b''],[])
        with RFSession(KEYBOARD,f) as k:
            self.assertEqual(k.recovery()['busy_recovered'],1)
            with self.assertRaises(RuntimeError):k.recovery()
            with self.assertRaises(RuntimeError):k.recovery()

    def test_v050_no_start(self):
        f=FakeHID([ptx(),hist(),b''],[prx(False)])
        c=Clock()
        with self.assertRaises(RuntimeError):
            synchronized_test(c,lambda *x:None,settings(40,2,0,0),hid_module=f,clock=c.now)
        self.assertFalse(any(x[1]==1 for x in f.commands))

    def test_50k_plan(self):
        self.assertEqual(test_plan(settings(40,2,0,0),50000,SWEEPS[0])[0][1],50)

if __name__=='__main__':unittest.main()
