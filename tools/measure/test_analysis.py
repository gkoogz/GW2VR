"""Checks against generated samples only, without a game or a running rig."""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase, main
from unittest.mock import patch
import runpy
import sys
import warnings
import numpy as np

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE/'light'))
from take import Take
sys.path.insert(0,str(HERE/'hop'))
from body import cloud, compare, locate
from patches import positions as patches, measure as coherent_step
from repeat import read_times, difference
sys.path.insert(0,str(HERE/'headset'))
from session import windows, report as session_report, shared_card_clock, scenery_groups, lighting_groups
from returns import summarize as focus_returns
from pace import compare as compare_pace, RATES, COUNTS

class SteamReturnTests(TestCase):
    @staticmethod
    def example_ranges():
        fields=dict.fromkeys(RATES+COUNTS,0)
        fields.update(session=2, seconds=5, focus='foreground', pairs=450, moving=0, turning=0, still=280,
                      world=1821, world_height=1821, eye=1821, eye_height=1821, adaptive=0,
                      light_rate=0, light_requested=0, anchors=0, paused=0, bypassed=0,
                      across=0, reused=0, probes=0, accepted=-1, order='old', cap_min=768, cap_max=768)
        return ([dict(fields,serial=i,shown_rate=32) for i in (1,2,3)] +
                [dict(fields,serial=i,shown_rate=48,light_rate=2,light_requested=2,
                      anchors=90,reused=350,paused=10) for i in (5,6,7)])

    def test_comparable_ranges(self):
        rows=self.example_ranges()
        out=StringIO()
        with redirect_stdout(out):
            compare_pace(rows,(1,3),(5,7))
        self.assertIn('+50.0%',out.getvalue())
        with self.assertRaisesRegex(ValueError,'overlap'):
            compare_pace(rows,(1,3),(3,5))
        with self.assertRaisesRegex(ValueError,'consecutive'):
            compare_pace(rows,(1,4),(5,7))
        del rows[1]['game']
        with self.assertRaisesRegex(ValueError,'Missing'):
            compare_pace(rows,(1,3),(5,7))

    def test_incomparable_ranges(self):
        for change in [dict(session=3),dict(eye_height=1800),dict(order='new'),dict(cap_max=512),
                       dict(focus='background'),dict(light_requested=1),dict(across=1),
                       dict(moving=300,still=0),dict(world_height=1300)]:
            rows=self.example_ranges()
            for w in rows[3:]:
                w.update(change)
            with self.subTest(change=change),self.assertRaises(ValueError):
                compare_pace(rows,(1,3),(5,7))

    def test_scenery_sampling(self):
        rows=list(windows([
            'Stereo window 2. Intervals 450, fresh 90, elapsed 5000 ms, p95 13 ms, peak 22 ms, World age mean 86.0',
            'Stereo work 2. GPU eye spans 63, mean 7.25 peak 14.55 ms',
            'GPU parts 2. Mean ms per pair over 63, priority 5. solid 2.42 light setup 0.1 light 1.69',
            'Stereo targets 2. World 1821 x 1821, display 1821 x 1821, adaptive 0.',
            'Scenery light 2. Requested 1, active 1, first eyes recorded 90, reprojected 360, across scenes 0, '
            'bypassed 0, accepted per mille 925 over 9 probes, resident 75 MiB.']))
        w=rows[0]
        groups=lighting_groups([w,dict(w,anchors=0),dict(w,across=400),dict(w,focus='background'),
                                dict(w,probes=0,accepted=-1),dict(w,light_rate=0)])
        self.assertEqual(len(groups),1)
        first,second=next(iter(groups.values()))
        self.assertEqual(first['light'],1.69)
        self.assertEqual(first['coverage'],92.5)
        self.assertNotIn('coverage',second)
        self.assertEqual(w['paused'],0)

    def test_scenery_automatic(self):
        row,=windows([
            'Stereo window 3. Intervals 450, fresh 90, elapsed 5000 ms, p95 13 ms, peak 22 ms, World age mean 86.0',
            'Stereo work 3. GPU eye spans 63, mean 7.25 peak 14.55 ms',
            'GPU parts 3. Mean ms per pair over 63, priority 5. solid 2.42 light setup 0.1 light 1.69',
            'Stereo targets 3. World 1821 x 1821, display 1821 x 1821, adaptive 0.',
            'Scenery light 3. Requested 2, active 2, first eyes recorded 42, reprojected 108, auto direct 300, '
            'bypassed 0, accepted per mille 757 over 4 probes, resident 75 MiB.'])
        self.assertEqual(row['paused'],300)
        self.assertEqual(row['across'],0)
        groups=lighting_groups([row,dict(row,paused=0),dict(row,paused=450,reused=0,anchors=0,accepted=-1,probes=0)])
        a,b=next(iter(groups.values()))
        self.assertEqual(a['coverage'],75.7)
        self.assertNotIn('coverage',b)

    def test_refresh_pacing(self):
        lines=[
            'Stereo window 4. Intervals 450, fresh 90, elapsed 5000 ms, p95 13 ms, peak 22 ms, World age mean 86.0',
            'Stereo work 4. GPU eye spans 63, mean 7.25 peak 14.55 ms',
            'GPU parts 4. Mean ms per pair over 63, priority 5. solid 2.42 light 1.69',
            'Stereo targets 4. World 1821 x 1821, display 1821 x 1821, adaptive 0.',
            'Game posts 4. Intervals 250 in 5000 ms.',
            'Scenery light 4. Requested 0, active 0, first eyes recorded 0, reprojected 0, auto direct 0, '
            'bypassed 0, accepted per mille -1 over 0 probes, resident 0 MiB.']
        original,=windows(lines)
        row,=windows(lines+['Quiet scenes 4. Rate 2, posts 250, settled 150, skips 100, interrupted 2, latest 50.'])
        broken,=windows(lines+['Quiet scenes 4. Rate 1, posts 40, settled 40, skips 5'])
        groups=lighting_groups([row,original,broken,dict(row,deferred=160),dict(row,observed=170),
                                dict(row,pace=1,latest=64),dict(row,pace=1)])
        self.assertEqual(sorted(k[-1] for k in groups),[0,1,2])
        self.assertEqual(sum(map(len,groups.values())),3)
        valid=next(g[0] for k,g in groups.items() if k[-1]==2)
        self.assertEqual(valid['quiet_percent'],60)
        self.assertEqual(valid['skip_percent'],40)

    def test_restart_and_shutdown(self):
        def state(second, old, new):
            return (f"Thu May  7 2026 12:00:{second:02}.400 [Info] - Transitioning XrSession "
                    f"from XR_SESSION_STATE_{old} to XR_SESSION_STATE_{new}")
        xr = [state(0,"IDLE","READY"), state(1,"VISIBLE","FOCUSED"),
              state(3,"FOCUSED","VISIBLE"), state(3,"VISIBLE","SYNCHRONIZED"),
              state(4,"IDLE","READY"), state(5,"VISIBLE","FOCUSED"),
              state(6,"FOCUSED","VISIBLE"), state(7,"VISIBLE","FOCUSED")]
        game = [f"2026-05-07 12:00:0{s}.100 [INFO] Focus returned after 1.2 s." for s in (3,4,6,6,9)]
        event = ('| [DashboardRequest] Send S->C {"reason":"ShowGame/ShowOverlay",'
                 '"target":{"overlay_key":"valve.steam.gamepadui.appoverlay.1284210.12"}}')
        dashboard = ["Thu May  7 2026 12:00:03.200 [Info] - Message",event.replace("1284210","123"),
                     "Thu May  7 2026 12:00:06.300 [Info] - Message",event,event,
                     "Thu May  7 2026 12:00:09.701 [Info] - Message",event]
        self.assertEqual(focus_returns(game, xr, dashboard), [[1,0,0,0],[2,1,1,1]])
        self.assertEqual(focus_returns(game, xr, []), [[1,0,0,0],[2,0,1,0]])

def take_at(folder,cols):
    m=np.zeros((2,cols))
    m[:,:10]=[[i,10*i,1,4,2,1,1,9,5,1] for i in range(2)]
    m[:,19]=1
    m[:,27:36]=[1,2,3,0,0,1,0,1,0]
    if cols>=61:
        m[:,52:61]=[6,3,1,4,2,0,8,1,1]
    if cols==74:
        m[:,73]=2
    np.savetxt(folder/'shot.txt',m)
    raw=np.zeros((2,2,2,4,4),dtype=np.uint8)
    raw[0,0,0,1]=[1,2,3,4]
    raw[:,1].view(np.float32)[:]=.25
    raw.tofile(folder/'shot.bin')
    return Take('shot',folder)

def report(serial,order,block,size=1822,active=True):
    # Deliberately split one report over multiple timestamps. A map can
    # interrupt the sequence and a session restart can reuse the serial.
    alt=', alternating' if active else ''
    return '\n'.join(f'2026-12-19 15:00:00.{100+serial*3+i} [test] {line}' for i,line in enumerate([
        f'Stereo window {serial}. World age mean 85.3 peak 146 ms.',
        f'Image order {serial}. {order}, block {block}, pairs old {int(order=="old")} new {int(order=="new")}, changes 0{alt}, world {size}, blocks ended early 0. Pairs/s 45, period 22.22 ms, at the headset image 0.4 ms. Pictures of an eye 3, taken 1/0/0, the same one again after 0 at the earliest.',
        f'Card {serial}. Of each second the game {420 if order=="new" else 432} ms, eyes 520 ms, neither 48 ms.']))

def summarize(rows):
    with TemporaryDirectory() as path:
        file=Path(path)/'sample.log'
        file.write_text('\n'.join(rows),encoding='utf-8')
        result=StringIO()
        with patch.object(sys,'argv',['order.py',str(file)]),redirect_stdout(result):
            runpy.run_path(str(HERE/'headset'/'order.py'),run_name='__main__')
        return result.getvalue()

class Measure(TestCase):
    def test_rec_count_ignores_notes(self):
        import take
        script=HERE/'light'/'rec.py'
        with TemporaryDirectory() as tmp:
            p=Path(tmp)
            (p/'status.txt').touch()
            (p/'takes').mkdir()
            def fill(_):
                if 'record ' not in (p/'control.txt').read_text():
                    return
                folder=p/'takes'
                take_at(folder,74)
                with (folder/'shot.txt').open('a') as notes:
                    notes.write('# body 0 1 24 0 1 5 0 2 5\n')
            result=StringIO()
            with patch.object(take,'RIG',p), patch('time.sleep',fill), redirect_stdout(result), \
                 patch.object(sys,'argv',[str(script),'shot','2','0','0','16','16']):
                runpy.run_path(str(script),run_name='__main__')
            self.assertIn('done 2 pairs',result.getvalue())

    def test_submitted_body(self):
        with TemporaryDirectory() as tmp:
            p=Path(tmp)
            t=take_at(p,74)
            del t.raw  # release the memory-mapped pixel file before Windows cleans up
            # The eye, the player and the game camera move. Only one
            # accessory moves on the body. The other three sit still.
            t.avatar[1,0]+=1.25
            t.cam[1,0]+=1.5
            rows=[f'# body {i} {tag} 120 {x} 1 5 {x} 2 5' for i in (0,1)
                  for tag in range(1,5) for x in [-.25*i+(.3*i if tag==4 else 0)]]
            with t.meta_path.open('a') as f:
                f.write(chr(10).join(rows)+chr(10))
            self.assertEqual(Take('shot',p).n,2)
            part=patches(t,rows)
            def result():
                return coherent_step(t,part,[1,0,0])
            step,jump,matched=result()
            self.assertEqual(matched[0],4)
            self.assertAlmostEqual(step[0],0)
            self.assertFalse(jump[0])
            for tag in range(1,4):
                part[1][tag][1][:,0]-=.12
            self.assertTrue(result()[1][0])
            part[1][1][1][1,0]+=.2
            self.assertFalse(result()[1][0])
            part[1][1]=(180,part[1][1][1])
            self.assertEqual(result()[2][0],3)
            t.change[0]=1
            self.assertEqual(result()[2][0],0)
            self.assertTrue(np.isnan(result()[0][0]))
            with self.assertRaises(ValueError):
                patches(t,rows+rows[:1])
            with self.assertRaises(ValueError):
                patches(t,['# body 0 1 123 0 1 2'])

    def test_surface_loss(self):
        from types import SimpleNamespace
        from visibility import compare
        w,h=96,80
        depths=np.full((3,h,w),.08/10,np.float32)
        # The head turns and moves parallel to a plane 10 m away. Generate
        # the correct eye depth analytically in each changing projection.
        yaw=np.array([0,.16,-.07])
        poses=[]
        for i,a in enumerate(yaw):
            c,s=np.cos(a),np.sin(a)
            rotation=np.array([[c,0,-s],[0,1,0],[s,0,c]])
            poses.append((rotation,np.array([.18*i,0,0])))
            depths[i,:,:]=.08*(c-s*(2*(np.arange(w)+.5)/w-1))/10
        t=SimpleNamespace(n=3,w=w,h=h,W=w,H=h,x=0,y=0,frame=np.arange(3),
            ms=np.array([10,33,56]),cam=np.tile([0,0,0,0,0,1,0,1,0,.75,1.1],(3,1)),
            tangents=lambda i:(-1,1,-1,1),world=lambda i:poses[i],z=lambda i:depths[i])
        a=compare(t,0,2)
        self.assertTrue(a['outside'].any() and a['centre'].any())
        self.assertTrue(a['match'].all() and not a['absent'].any())
        # An occluder is a legitimate change. A false hole behind the
        # same visible surface must instead be detected on the next pair.
        depths[1,28:54,22:44]=.08/3
        self.assertFalse(compare(t,0,2)['absent'].any())
        depths[1,28:54,22:44]=0
        b=compare(t,0,2)
        self.assertGreater(b['blink'].sum(),50)
        self.assertEqual(b['blink'].sum(),b['absent'].sum())
        self.assertEqual(b['blink'].sum(),b['sky'].sum())
        t.frame[2]+=1
        self.assertFalse(compare(t,0,2)['checked'].any())
        with self.assertRaises(ValueError):
            compare(t,1,2)

    def test_budget_windows(self):
        lines=['Stereo window 19. Intervals 404, fresh 114, elapsed 5010 ms, p95 18.0 ms, peak 32 ms, World age mean 52.1',
               'Stereo targets 19. World 1822 x 1822, display 1822 x 1822, adaptive 0',
               'Rolling scenery 19. Scenes 113, limit MiB 768 to 768, peak charged MiB 674, above 512 on 43. Refused slots / records / memory only 40/5/19.']
        w=next(windows(lines))
        key=(0,1822,1822,0,'unknown',768)
        self.assertEqual(list(scenery_groups([w])),[key])
        self.assertEqual([w[k] for k in ('scenes','charge','extended','slots','records','memory')],[113,674,43,40,5,19])
        self.assertEqual(len(scenery_groups([w,dict(w,world=1440),dict(w,cap_min=1024,cap_max=1024)])),3)
        for change in (dict(focus='transition'),dict(focus='background'),dict(cap_min=512),dict(seconds=.5),dict(extended=114)):
            self.assertFalse(scenery_groups([dict(w,**change)]))
        self.assertFalse(scenery_groups(windows(lines[:2]+[lines[2].replace('19.', '12.')])))
        with redirect_stdout(StringIO()) as display:
            session_report([w])
        self.assertIn('113 43 674 40 5 19',display.getvalue())

    def test_card_clock(self):
        w='Stereo window 9. Intervals 400, fresh 106, elapsed 5000 ms, p95 20 ms, peak 30 ms, World age mean 51.0'
        card=('Card 9. Of each second the game 320 ms, eyes 600, neither 80, over 5.0 s. '
              'Game pictures 200 at 8.00 ms, longest 12.22. Order early. '
              'Not measured 0 game pictures, 0 of 400 eye pairs.')
        rows=list(windows([w,card]))
        self.assertTrue(shared_card_clock(rows[0]))
        with redirect_stdout(StringIO()) as out:
            session_report(rows)
        self.assertIn('4.00 ms per pair',out.getvalue())
        self.assertIn('7.50 ms per pair',out.getvalue())
        for before,after in [('game 320','game 312'),('Card 9.','Card 7.'),('5.0 s','1.0 s'),
                             ('0 of 400','1 of 400'),('0 of 400','0 of 15'),
                             ('0 game pictures','3 game pictures'),('Order early','Order changed')]:
            self.assertFalse(shared_card_clock(next(windows([w,card.replace(before,after)]))))
        self.assertFalse(shared_card_clock(next(windows([w,'Card 9. No shares: the clocks differ.']))))

    def test_log_focus(self):
        def window(serial):
            return f'Stereo window {serial}. Intervals 210, fresh 56, period 11.11 ms, elapsed 5000.0 ms, p95 24 ms, peak 125.3 ms, World age mean 122.0 peak 210.3 ms.'
        rows=['2026-12-19 15:00:'+ts+'.000 [test] '+line for ts,line in [
            ('10',window(1)),('12','Guild Wars 2 is in the background.'),
            ('15',window(2)),('20',window(3)),
            ('20','Player cadence 3. Continuous intervals / changes 210/140. Holds reaching 100 / 200 ms 1/0. Longest 121.0 ms.'),
            ('20','Frame steps 3. Mean/peak ms blocked in xrEndFrame 12.3/112.4.'),
            ('21','Focus returned after 9.0 s.'),('25',window(4)),('30',window(5))]]
        seen=list(windows(rows))
        self.assertEqual([x['focus'] for x in seen],
                         ['foreground','transition','background','transition','foreground'])
        self.assertEqual(seen[2]['pose'],28)
        self.assertEqual(seen[2]['stereo'],42)
        self.assertAlmostEqual(seen[2]['end_peak'],112.4)

    def test_pair_costs_and_image_errors(self):
        result='pose,width,height,repeat,reference_gpu_ms,eye_gpu_ms,second_eye_gpu_ms\n8,1822,1822,0,9.9,.4,.3\n'
        self.assertAlmostEqual(read_times(result,1822,8,1)[0],.7)
        with self.assertRaises(ValueError):
            read_times(result,1822,8,3)
        with self.assertRaises(ValueError):
            read_times(result,3036,8,1)
        reference=np.zeros((2,2,4),np.uint8)
        test=reference.copy()
        test[:,:,3]=255
        test[0,0,:3]=[7,9,21]
        self.assertEqual(difference(reference,test),(5.25,25.,25.,21))

    def test_old_and_new(self):
        for cols in (38,52,61,73,74):
            with self.subTest(cols=cols),TemporaryDirectory() as path:
                t=take_at(Path(path),cols)
                self.assertEqual(tuple(t.rgb(0)[0,1]),(3,2,1))
                self.assertEqual(t.z(0)[0,0],.25)
                np.testing.assert_allclose(t.world(0)[1],[1,2,3])
                self.assertEqual(t.tracked is not None,cols>=61)
                self.assertEqual(t.pose is not None,cols>=73)
                if cols>=61:
                    np.testing.assert_equal(t.avatar[1],[4,2,0])
                    np.testing.assert_equal(t.depth_size[1],[6,3])
                del t
    def test_recorded_world_matches_left_eye(self):
        # Equal camera poses need not mean equal worlds. The old scene
        # number is usable only one row later and not across missing data.
        for cols,sequence in ((52,[7,8,8,9,9,10,11,12]),(74,[8,8,9,9,10,11,12,13])):
            with self.subTest(cols=cols),TemporaryDirectory() as path:
                p=Path(path)
                t=take_at(p,cols)
                m=np.repeat(t.meta[:1],len(sequence),axis=0)
                raw=t.raw[:1].copy()
                del t
                m[:,0]=[1,2,3,4,6,7,8,9]
                m[:,1]=[5,15,25,35,45,200,190,210]
                m[:,2]=sequence
                np.savetxt(p/'shot.txt',m)
                np.repeat(raw,len(m),axis=0).tofile(p/'shot.bin')
                t=Take('shot',p)
                np.testing.assert_equal(t.reported_scene,sequence)
                if cols==52:
                    np.testing.assert_equal(t.scene,[8,8,9,-1,-1,-1,12,-1])
                    np.testing.assert_equal(t.change,[0,1,-1,-1,-1,-1,-1])
                    self.assertIsNone(t.fit)
                else:
                    np.testing.assert_equal(t.scene,sequence)
                    np.testing.assert_equal(t.change,[0,1,0,-1,-1,-1,1])
                    self.assertEqual(t.fit.shape,(8,14))
                del t

    def test_world_decision_does_not_depend_on_camera_motion(self):
        from types import SimpleNamespace
        import judge
        t=SimpleNamespace(n=4,cam=np.zeros((4,11)),ms=np.arange(4)*20,
                          adjacent=np.ones(3,dtype=bool),fit=None,change=np.array([1,0,-1]))
        t.cam[-1,0]=1
        def fitted(t,i,j):
            return 0,np.array([i*.1,0,0]),1200
        with patch.object(judge,'fit',side_effect=fitted), redirect_stdout(StringIO()):
            np.testing.assert_allclose(judge.report(t,'still'),[.1])
            np.testing.assert_allclose(judge.report(t,'legacy',True),[.3])
            t.change[:]=-1
            self.assertEqual(judge.report(t,'gap').size,0)

    def test_recording_integrity(self):
        with TemporaryDirectory() as path:
            p=Path(path)
            t=take_at(p,74)
            m=t.meta.copy()
            del t
            for col,value in [(0,.5),(2,3.5),(9,2),(54,3),(61,np.inf),(73,3)]:
                bad=m.copy()
                bad[0,col]=value
                np.savetxt(p/'shot.txt',bad)
                with self.assertRaises(ValueError):
                    Take('shot',p)
            np.savetxt(p/'shot.txt',m[:,:65])
            with self.assertRaises(ValueError):
                Take('shot',p)

    def test_independent_body_bands(self):
        # Five samples have the same player position relative to the eye
        # while the whole camera moves and rotates. Deliberately include
        # an offset crop, asymmetric tangents and a far background plane.
        class Runner:
            W,H,x,y,w,h=864,800,275,248,264,315
            frame=np.arange(5)
            ms=frame*15.
            tracked=np.ones(5,dtype=bool)
            avatar=np.zeros((5,3))
            avatar[:,2]=np.arange(5)*.35
            def world(self,i):
                a=.025*(i-2)
                c,s=np.cos(a),np.sin(a)
                return np.array([[c,0,-s],[0,1,0],[s,0,c]]),self.avatar[i]+[0,1,-4]
            def tangents(self,i):
                return -.9,1.1,-1,1
            def z(self,i):
                # Analytic intersection with a 2 m tall slab perpendicular
                # to world Z. First shift the shirt only, then the whole body.
                y,x=np.mgrid[:self.h,:self.w]
                dx=(x+self.x+.5)/self.W*2-.9
                dy=1-(y+self.y+.5)/self.H*2
                a=.025*(i-2)
                den=np.cos(a)-dx*np.sin(a)
                distance=4.+(.16 if i>=3 else 0)
                if i==1:
                    distance=np.where(np.abs(dy*4/den)<.2,3.8,4.)
                depth=distance/den
                surface=(np.abs((dx*np.cos(a)+np.sin(a))*depth)<.23)&(np.abs(dy*depth)<1)
                return .08/np.where(surface,depth,12)
        t=Runner()
        bands=np.array([locate(cloud(t,i,.62,2.2),2.) for i in range(5)])
        axis=np.array([0.,0.,1.])
        steps,valid,jump=compare(t,bands,axis)
        self.assertTrue(valid.all())
        self.assertAlmostEqual(steps[0,0],-.20,places=4)
        np.testing.assert_allclose(steps[2],[.16]*3,atol=.0001)
        np.testing.assert_equal(jump,[False,False,True,False])
        t.frame[3:]+=1
        self.assertFalse(compare(t,bands,axis)[2].any())

    def test_reject_incomplete(self):
        with TemporaryDirectory() as path:
            p=Path(path)
            t=take_at(p,52)
            del t
            raw=(p/'shot.bin').read_bytes()
            (p/'shot.bin').write_bytes(raw[:-1])
            with self.assertRaisesRegex(ValueError,'interrupted'):
                Take('shot',p)
            (p/'shot.bin').write_bytes(raw)
            m=np.loadtxt(p/'shot.txt')
            for col,val in [(0,0),(3,7),(7,3)]:
                bad=m.copy()
                bad[1,col]=val
                np.savetxt(p/'shot.txt',bad)
                with self.assertRaises(ValueError):
                    Take('shot',p)
            with self.assertRaises(ValueError):
                Take('../shot',p)
    def test_match_one_report(self):
        rows=[report(i,'old',0) for i in range(3)]
        rows+=[report(i,'new',1 if i<5 else 2) for i in range(3,7)]
        rows+=[report(7,'old',3,active=False)]
        rows+=[report(8,'old',3).replace(', alternating',', alternating, background')]
        out=summarize(rows)
        self.assertIn('new blocks compared: 2',out)
        self.assertRegex(out,r'game, ms of card a second\s+432\.00\s+420\.00\s+-12\.00')
        self.assertIn('9 windows, 2 left out',out)
        self.assertIn('Fewer than 5',out)
    def test_separate_sessions_and_sizes(self):
        rows=[report(i,'old',0) for i in range(6,9)]
        rows+=[report(i,'new',1) for i in (1,2)]
        self.assertIn('new blocks compared: 0',summarize(rows))
        rows=[report(i,'old',0) for i in range(3)]
        rows+=[report(3,'new',1),report(4,'new',1,1440)]
        self.assertIn('new blocks compared: 0',summarize(rows))

if __name__=='__main__':
    with warnings.catch_warnings():
        warnings.simplefilter('error',ResourceWarning)
        main()
