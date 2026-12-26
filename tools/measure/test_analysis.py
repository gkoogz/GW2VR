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
from session import windows, report as session_report, shared_card_clock, scenery_groups
from sky_separation import steps, sky_pixels, owners, inspect
from surface_line import changed as changed_line
from sky_retention import basis as sky_basis, project as project_sky, score as sky_score
from sky_edges import directions
from material_coverage import proposals, write_proposals, candidate, read_bank, report as material_report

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

class RigAnalysis(TestCase):
    def test_rehearsal_boundaries(self):
        from boundary import read,metric,eligible
        from dataclasses import replace
        with TemporaryDirectory() as tmp:
            path=Path(tmp)
            lines=[]
            for i in [1,0]:
                name='pair-%06d.jpg'%(i+1)
                (path/name).touch()
                lines.append(f'{name}  12:00:00.000  frame {123+i}  projection  eye 1822 x 1822  saved 910 x 455  quality 0.85  24000 bytes  head yaw 0.00 pitch 0.00 roll 0.00 pos 0.000 0.000 0.000  clock {59980+i*25}.0 ms  block {i} at {5 if i else 59980}.0 late eyes {2*i} scene 4 world 1822 check 1')
            (path/'pairs.txt').write_text(chr(10).join(lines))
            a,b=read(path)
            self.assertEqual((a.number,a.block,b.block,b.size),(123,0,1,1822))
            self.assertFalse(eligible(a,b))
            for changes in (dict(number=125),dict(eyes=1),dict(size=1600),dict(pose=(1,0,0,0,0,0))):
                self.assertTrue(eligible(a,replace(b,**changes)))
        x=np.zeros((2,8),np.uint8)
        y=x.copy()
        y[:,4:]=255
        check=metric(x,y)
        np.testing.assert_allclose(check,[[0,0,0],[255,100,0]])
        with self.assertRaises(ValueError):
            metric(x,y[:,1:])

    def test_transfer_summary(self):
        with patch.object(sys,"path",[str(HERE)]+sys.path):
            from copies import totals,parse
        samples=['[INFO] Capture copies 1. captured x2, surface span 5.000 ms. geometry 4/20480/2/16384',
                 'Other timings',
                 'Capture copies 1. full x1, surface span 1.000 ms. constants 1/16/1/16',
                 'Capture copies 2. captured x6, surface span 3.000 ms. geometry 6/6144/4/4096']
        groups=totals(parse(samples))
        self.assertEqual(groups['captured']['bins']['geometry'],[10,26624,6,20480])
        self.assertEqual(groups['captured']['span']/groups['captured']['frames'],3.5)
        self.assertEqual(groups['full']['frames'],1)
        for bad in ('geometry 3/9/4/9','constants 1/4/1/5','geometry 5/10/0','colour'):
            with self.assertRaises(ValueError):
                totals(parse(['Capture copies 1. captured x2, surface span 1.000 ms. '+bad]))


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

class ReceiverComparison(TestCase):
    @staticmethod
    def view():
        return np.array([0, 0, 1, 16, 12, 800, 1, 1, 1, -.08,
                         0, 0, 0, 1, 7, -33, 1, -1, 1, -1, 1, 0], float)

    def test_only_changes_over_unaffected_game_sky(self):
        img = np.zeros((12, 16, 3),np.uint8)
        alt = img.copy()
        alt[:, 8:] = 127
        z = np.ones(img.shape[:2], np.float32)
        d = z.copy()
        d[0, 7] = .5
        z[1, 8] = .7
        z[2, 8] = np.nan
        (x, y, _, _), vertical = steps(img, img, img, alt, z, d)
        self.assertEqual(list(x), [7]*9)
        self.assertEqual(list(y), list(range(3, 12)))
        self.assertFalse(vertical[0].size)
        for old in range(3):
            images = [img]*3
            images[old] = alt
            self.assertFalse(any(t[0].size for t in steps(*images, alt, z, d)))
        self.assertEqual(len(next(steps(img, img, img, alt[:, ::-1], z, d))[0]), 9)

    def test_eye_projection_ignores_position_and_uses_inverse_rotation(self):
        view = self.view()
        x, y = np.array([1.5, 7.5]), np.array([.5, 4.5])
        a, b, visible = sky_pixels(view, (12, 16), x, y)
        self.assertEqual(list(a), [0, 4])
        self.assertEqual(list(b), [1, 7])
        self.assertTrue(visible.all())
        view[10:14] = (0, 0, np.sqrt(.5), np.sqrt(.5))
        a, b, visible = sky_pixels(view, (12, 16), x, y)
        self.assertEqual(list(a), [1, 5])
        self.assertEqual(list(b), [15, 10])
        self.assertTrue(visible.all())
        view[10:14] = (0, 1, 0, 0)
        self.assertFalse(sky_pixels(view, (12, 16), x, y)[2].any())

    def test_surface_conventions(self):
        with TemporaryDirectory() as tmp:
            p = Path(tmp)
            view = self.view()
            depth = np.ones((1, 6), np.float32)
            self.assertIsNone(owners(p, view, depth))
            (p/'surface.tsv').write_text('1.0001 -0.08 0.5')
            for name, data in [
                    ('coverage', [1, .48, .5, .49, .5, .4]),
                    ('linked', [1, 1, 1, .49, .5, 1]),
                    ('readers', [0, 0, 0, 0, 0, .9])]:
                np.float32(data).tofile(p/f'00-0-{name}.f32')
            self.assertEqual(owners(p, view, depth).tolist(), [[0, 1, 2, 3, 4, 5]])
            (p/'surface.tsv').write_text('1 -0.08 0.5')
            self.assertEqual(owners(p, view, depth).tolist(), [[0, 1, 1, 3, 3, 5]])
            (p/'surface.tsv').write_text('1 -0.08 0')
            with self.assertRaises(ValueError):
                owners(p, view, depth)

    def test_compare_only_an_entire_pair(self):
        with TemporaryDirectory() as tmp, redirect_stdout(StringIO()):
            p = Path(tmp)
            with self.assertRaises(ValueError):
                inspect(p)
            np.savetxt(p/'eyes.tsv', self.view()[None, :])
            img = np.zeros((12, 16, 3), np.uint8)
            for name in ['before', 'after', 'world', 'clean', 'final']:
                if name == 'clean':
                    img[:, 8:] = 90
                (p/f'00-0-{name}.ppm').write_bytes(b'P6\n16 12\n255\n'+img.tobytes())
            z = np.ones((12, 16), np.float32)
            for name in ['depth', 'effect-depth', 'native-depth']:
                if name == 'native-depth':
                    z.fill(0)
                    z[2:4] = .5
                z.tofile(p/f'00-0-{name}.f32')
            (p/'complete').touch()
            self.assertEqual(inspect(p), (12, 12, 10, 10))
            (p/'00-0-native.ppm').write_bytes(b'P6\n8 6\n255\n'+bytes(8*6*3))
            with self.assertRaises(ValueError):
                inspect(p)  # depth and native raster disagree
            z[::2, ::2].tofile(p/'00-0-native-depth.f32')
            self.assertEqual(inspect(p), (12, 12, 10, 10))


class LineReport(TestCase):
    def test_draw_boundaries_preserve_signed_byte_changes(self):
        with TemporaryDirectory() as tmp:
            p = Path(tmp)
            with self.assertRaises(ValueError):
                list(changed_line(p))
            img = np.zeros((3, 12, 3), np.uint8)
            img[1, 4:] = 220
            img[2, 4:] = 20
            (p/'surface.ppm').write_bytes(b'P6\n12 3\n255\n'+img.tobytes())
            meta = 'index y height count route vertex pixel flags\n'
            meta += '0 2 8 93 13 1 3 256\n1 2 8 12 14 3 8 32768\n'
            (p/'draws.tsv').write_text(meta)
            (p/'complete').touch()
            a, b = list(changed_line(p))
            self.assertEqual((a['pixels'], a['depth'], a['peak_change']), (8, 1, 220))
            self.assertEqual((b['pixels'], b['blend'], b['peak_change']), (8, True, 200))
            self.assertEqual(len(list(changed_line(p, threshold=210))), 1)
            self.assertFalse(list(changed_line(p, 0, 4)))
            (p/'draws.tsv').write_text(meta.replace('1 2 8', '1 4 8'))
            with self.assertRaises(ValueError):
                list(changed_line(p))


class KeptSky(TestCase):
    def test_direction_mapping_ignores_camera_translation(self):
        a = np.array([0.,2.,0.,0.,1.,0.,1.,0.,4.,3.,400.])
        b = a.copy()
        b[1], b[8], b[9] = 9., 100., -10.
        b[2:5] = [1.,0.,0.]
        v = np.zeros(22)
        v[6:8] = [.9,.6]
        v[13] = 1.
        v[17:21] = [-1,1,-1,1]
        ray, _ = directions(v, sky_basis(a), 120, 70, np.array([60.,90.]),np.array([35.,35.]))
        x,y,ok = project_sky(ray,sky_basis(a),v[6:8],180,96)
        np.testing.assert_allclose(x,[90.,140.])
        np.testing.assert_allclose(y,[48.,48.])
        self.assertTrue(ok.all())
        self.assertFalse(project_sky(ray,sky_basis(b),v[6:8],180,96)[2].any())
        b[2:5] = a[2:5]
        self.assertTrue(np.array_equal(sky_basis(a), sky_basis(b)))
        b[5:8] = a[2:5]
        with self.assertRaises(ValueError):
            sky_basis(b)

    def test_spill_and_feature_loss_reported_separately(self):
        ref=np.zeros((200,3))
        ref[:30]=210
        image=ref.copy()
        image[:10]=90
        image[-12:]=75
        self.assertEqual(sky_score(ref,image)[:4],(20,30,12,170))
        with self.assertRaises(ValueError):
            sky_score(ref[30:],image[30:])


class MaterialCoverage(TestCase):
    def test_only_suggest_contiguous_shapes(self):
        end = 'SV_Position:float4:2:15|'
        key = 'TEXCOORD1:float3:1:7|TEXCOORD0:float2:0:3|'+end
        self.assertEqual(candidate('history|'+key), 'h23')
        self.assertEqual(candidate('live|'+key), 'l23')
        tint = 'COLOR0:float3:0:7|TEXCOORD0:float4:1:15|'+end
        self.assertEqual(candidate('history|'+tint), 'hc34')
        self.assertIsNone(candidate('live|'+tint.replace(':0:7', ':0:3')))
        self.assertIsNone(candidate('history|'+tint.replace('COLOR0', 'COLOR1')))
        for k in [key.replace('TEXCOORD1', 'TEXCOORD0'), key.replace('TEXCOORD1', 'TEXCOORD2'),
                  key.replace('TEXCOORD1', 'NORMAL'), key[:-1], key.replace('2:15', '2:3')]:
            self.assertIsNone(candidate('live|'+k))

    def test_propose_only_well_formed_new_recipes(self):
        key = 'live|TEXCOORD0:float3:0:7|TEXCOORD1:float1:0:8|SV_Position:float4:1:15|'
        old = 'live|TEXCOORD0:float3:0:7|SV_Position:float4:1:15|'
        keys = [key, key.replace('live', 'history'), old]
        self.assertEqual(proposals(keys, {old}), ['31'])
        self.assertEqual(proposals(keys, set(keys)), [])
        for bad in [key.replace(':8|', ':4|'), key.replace(':7|', ':5|'),
                    key.replace(':1:15', ':32:15'), key.replace('float1', 'float2'),
                    key.replace(':0:8', ':1:8'), key.replace('TEXCOORD1', 'COLOR0'),
                    'live|SV_Position:float4:0:15|']:
            self.assertIsNone(candidate(bad))
        with TemporaryDirectory() as tmp:
            out = Path(tmp)/'proposed.txt'
            with self.assertRaises(ValueError):
                write_proposals(out, ['invalid'])
            write_proposals(out, proposals(keys, {old}))
            with self.assertRaises(FileExistsError):
                write_proposals(out, [])
            self.assertEqual(out.read_text(), '    "31",\n')

    def test_compare_exact_keys_and_reject_incomplete_reports(self):
        with TemporaryDirectory() as tmp:
            p = Path(tmp)
            bank, log = p/'bank.txt', p/'layouts.csv'
            bank.write_text('{"live|A|",0},\n{"live|B|",0},\n')
            log.write_text('layout,lost\nlive|A|,0\nlive|A|,0\nlive|C|,0\n')
            with redirect_stdout(StringIO()) as out:
                material_report(log, read_bank(bank))
            self.assertIn('1/2 unique', out.getvalue())
            log.write_text('layout,lost\nlive|A|,1\n')
            with self.assertRaises(ValueError):
                material_report(log, read_bank(bank))
            bank.write_text('{"live|A|",0},\n{"live|A|",0},\n')
            with self.assertRaises(ValueError):
                read_bank(bank)


class TurnVisibility(TestCase):
    def setUp(self):
        self.tmp = TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def take(self, name, headings=(0, 0, 0, 0), size=1822, miss=0, mutate=None):
        from turn_visibility import Sight, ROWS, COLS
        path = Path(self.tmp.name)/name
        m = np.zeros((len(headings), 104))
        depth = np.zeros((len(m), 2, ROWS, COLS), dtype='<f4')
        for i, yaw in enumerate(headings):
            m[i, :6] = [2*i+1, 22*i, 1+i, size, size, 1]
            m[i, 34:45] = [0,0,0, 0,0,1, 0,1,0, 1,1.8]
            m[i, 103] = 3
            a = np.radians(yaw)
            for e, offset in enumerate((12, 23)):
                h = .032*(2*e-1)
                m[i, offset:offset+11] = [0,np.sin(.5*a),0,np.cos(.5*a),
                                         h*np.cos(a),0,-h*np.sin(a), -1.65,1.23,-1.4,1.5]
                x = (np.floor((np.arange(COLS)+.5)*size/COLS)+.5)/size
                angle = np.arctan(-1.65+2.88*x)-a
                depth[i, e, :, angle<.3] = .008
            if miss and i in (1, 2):
                depth[i, 0, 1:-1, 50:50+miss] = 0
                depth[i, 1, 1:-1, 70:70+miss] = .003
        if mutate:
            mutate(m, depth)
        np.savetxt(path.with_suffix('.txt'), m)
        depth.tofile(path.with_suffix('.bin'))
        return Sight(path)

    def test_history_witness(self):
        from history_witness import comparison_rows, returns, compare
        refs = [self.take('slow1'),self.take('slow2')]
        def change(m,d):
            m[1:,34] = 2
            # Keep the headset at the fixed seat even as GW2 orbits.
            m[1:,16] -= 2
            m[1:,27] -= 2
            m[1:,48:51] = 0
            d[1,:,:,45:48] = 0
            d[4,:,:,48:57] = 0
        t = self.take('turn',(0,1,22,19,0,-1),mutate=change)
        m = np.loadtxt(Path(self.tmp.name)/'turn.txt')
        ids = np.array([1])
        cost = np.array([622.])
        a = np.rec.fromrecords([(2,164*(1<<20),40)],names='scene,kept,eligible')
        nxt = comparison_rows(m,ids,cost,768)
        np.testing.assert_array_equal(nxt,[1])
        j, old = returns(t,m,a,ids,cost,768,len(m))
        np.testing.assert_array_equal(j,[4])
        np.testing.assert_array_equal(old,[0])
        matched, n = compare(t,refs,j,old)
        self.assertEqual(len(matched),1)
        np.testing.assert_array_equal(n[0],np.full((2,2),24*9))
        m[2,52] = 630*1024
        self.assertEqual(len(returns(t,m,a,ids,cost,768,len(m))[0]),0)
        self.assertEqual(len(returns(t,m,a,ids,cost,1024,len(m))[0]),1)
        t.slots[3,:3,3] = 1
        self.assertEqual(len(returns(t,m,a,ids,cost,1024,len(m))[0]),0)
        m[1,2] += 1
        self.assertEqual(len(comparison_rows(m,ids,cost,768)),0)

    def test_matched_eyes(self):
        from turn_visibility import measure, longest
        a = self.take('slow')
        b = self.take('fast', (.7,-1.,1.,0,20), 911, 14)
        idx, result = measure(a, b, a.window(), b.window())
        np.testing.assert_array_equal(idx, [0,1,2,3])
        np.testing.assert_allclose(result[:, 0, 1], np.array([0,6.25,6.25,0])*22/24)
        np.testing.assert_allclose(result[:, 1, 2], np.array([0,6.25,6.25,0])*22/24)
        np.testing.assert_array_equal(result[:, 0, 2], 0)
        np.testing.assert_array_equal(result[:, 1, 1], 0)
        self.assertTrue(np.all((result[:, :, 0] > 60) & (result[:, :, 0] < 70)))
        self.assertEqual(longest(b, idx, result[:, 0, 1]>3), 22)
        self.assertEqual(longest(b, idx, result[:, 1, 1]>3), 0)
        # Frame-by-frame changes in depth resolution are valid if both
        # eyes in each recorded pair used the same surface size.
        c = self.take('scaled', mutate=lambda m,d:m.__setitem__((1,slice(3,5)),[1640,1640]))
        idx2, check = measure(c,b,c.window(),b.window())
        np.testing.assert_array_equal(idx2, idx)
        np.testing.assert_allclose(check[:, :, 1:], result[:, :, 1:])
        np.testing.assert_array_equal(b.window(10, 50), [1,2])

    def test_matched_turn_mass(self):
        from turn_match import summarize, balance
        # Opposite directions, a sub-native grid, a missing sector and a
        # lag-only mismatch must not bias the shared sample distribution.
        a=np.array([[  9, 40,900,890, 1, 2.,.25,0],
                    [  2, 47,900,890, 2, 0.,.50,1],
                    [-51,-32,900,890,-4, 4.,.25,1],
                    [  5,-42,900,890, 1,99., 0.,0],
                    [  6, 40,700,690, 2,99., 0.,0],
                    [ 43,-42,900,890, 1,99., 0.,0]])
        b=np.array([[  1, 41,900,890, 3,1., 0.,0],
                    [305,-31,900,890,-9,3., 0.,1]])
        wa,wb,count,bins=balance(a,b,speed=20)
        self.assertEqual((count,bins),(2,2))
        np.testing.assert_allclose(wa,[.5,.5,1,0,0,0])
        np.testing.assert_allclose(wb,[1,1])
        self.assertAlmostEqual(summarize(a,wa)['gap'],2.5)
        self.assertAlmostEqual(summarize(a,wa)['above3'],50)
        wa,wb,count,bins=balance(b,a,lag=5.)
        np.testing.assert_allclose(wa,[1,0])
        np.testing.assert_allclose(wb,[.5,.5,0,0,0,0])
        with self.assertRaises(ValueError):
            balance(a[3:],b)
        with self.assertRaises(ValueError):
            balance(a,b,sector=11.)
        with self.assertRaises(ValueError):
            balance(a,b,speed=0.)

    def test_steering_turn_window(self):
        from steering import evaluate, wrap, load
        np.testing.assert_allclose(np.degrees(wrap(np.radians([358.,-358.]))), [-2.,2.])
        p = Path(self.tmp.name)/'steering.csv'
        cols = 'at,inputTime,stamp,prediction,seq,tick,sample,validRate,grip,moving,yaw,pitch,rate,lift,desk,deskRate,camera,tilt,body,sweep,sweepTilt,delay,period,smooth,elapsed,interval,packet,packetYaw,packetPitch,age,filteredAge,secant,lead,pan,horizon,bound,preparation,error,speed,allowance,gain,coast,pending,confirmed,dx,dy,foreign,failed,lost'.split(',')
        first = {k:0 for k in cols}
        with p.open('w') as f:
            print(*cols, file=f, sep=',')
            for i in range(8):
                row = first | dict(at=1000+i*11, inputTime=1000+i*11, validRate=1, yaw=3.11,
                                   rate=-4, packetYaw=-3.11, camera=3.11, speed=(460 if i%2 else 0),
                                   packet=927+i*11, lead=-.23, bound=.23, allowance=.1)
                print(*(row[k] for k in cols),file=f,sep=',')
        a=load(p)
        result=evaluate(a,1000,1080)
        self.assertEqual(result['rows'],8)
        self.assertEqual(result['extended'],4)
        # Calibration has its own lead. The extended limit is inactive.
        a['bound'][1]=a['allowance'][1]=0
        self.assertEqual(evaluate(a,1000,1080)['extended'],3)
        self.assertAlmostEqual(result['source'],0)
        self.assertAlmostEqual(result['shown'],np.degrees(2*np.pi-6.22))
        a['packet']=0
        self.assertIsNone(evaluate(a,1000,1080)['shown'])
        with self.assertRaises(ValueError):
            evaluate(a,2000,2080)

    def test_adoption_spans(self):
        from spans import adoptions, scene_cost
        path = Path(self.tmp.name)/'adoptions.csv'
        source = ('scene,start,surface,readers,outline,separate,history,casters,swap,lost\n'
                  '4,10,1,2,3,4,5,6,7,0\n5,38,1,2,506,4,5,6,7,0\n')
        path.write_text(source)
        self.assertEqual([r['elapsed'] for r in adoptions(path)], [28, 531])
        messages = StringIO()
        with redirect_stdout(messages):
            scene_cost(path)
        self.assertIn('outline 506.000 ms, scene 5', messages.getvalue())
        for old, new in [('506','inf'), ('506','-1'), ('38','37'), ('7,0','7,1')]:
            path.write_text(source.replace(old,new))
            with self.assertRaises(ValueError):
                adoptions(path)

    def test_turn_trial_clock(self):
        from turn_trials import load_pairs, trial, join
        ref, t = self.take('reference'), self.take('fast', miss=14)
        file = Path(self.tmp.name)/'pairs.csv'
        file.write_text('frame,scene,generation,age,width,end,lost\n' +
                        ''.join(f'{i+1},{1+i//2},3,{i},1822,{11*i+.003},0\n' for i in range(7)))
        p = load_pairs(file)
        row = trial(p, ref, t)
        self.assertEqual(row['matched'], 4)
        self.assertAlmostEqual(row['pairs_s'], 1000/11)
        self.assertAlmostEqual(row['worlds_s'], 500/11)
        self.assertAlmostEqual(row['age_ms'], 3)
        self.assertAlmostEqual(row['gap_pct'], 6.25*22/24/4)
        self.assertAlmostEqual(row['farther_pct'], row['gap_pct'])
        self.assertEqual(row['R95_pct'], 0)
        for key, index in [('generation',1), ('frame',2), ('scene',2), ('end',2), ('width',2)]:
            with self.subTest(key):
                q = p.copy()
                q[key][index] += 20
                with self.assertRaises(ValueError):
                    join(q, t, t.window())
        with self.assertRaisesRegex(ValueError, 'Incomplete'):
            trial(p, ref, t, 10, 90)
        with self.assertRaisesRegex(ValueError, 'independent'):
            trial(p, t, t)
        with file.open('a') as f:
            f.write('8,5,3,7,1822,77.003,1\n')
        with self.assertRaisesRegex(ValueError, 'invalid'):
            load_pairs(file)

    def test_edge_history(self):
        from turn_visibility import edge_support
        t = self.take("arc")
        t.source_yaw[:] = [140, -140, -40, 54]
        t.yaw[:] = [175, -175, 0, 54]
        # Two active views across the seam, one dormant packet and no lag.
        t.slots[:, 0, 0] = [1200, 34700, 26000, 18000]
        t.slots[:, 0, 3] = [5, 5, 1, 5]
        delta, good = edge_support(t, np.arange(4))
        np.testing.assert_allclose(delta, [-35, 35, -40, 0])
        np.testing.assert_array_equal(good, [True, True, False, False])
        t.slots[0, 0, 0] = 30700
        t.slots[1, 0, 0] = 23500
        t.slots[2, 0, 3] = 7
        np.testing.assert_array_equal(edge_support(t, np.arange(4))[1], [False, False, True, False])

    def test_distinct_slow_worlds(self):
        from turn_visibility import measure
        def clear_first(m,d):
            d[0,:,:,:] = 0
            m[1,2] = 1
        ref = self.take('empty', (0,0,4,4), mutate=clear_first)
        test = self.take('test')
        with self.assertRaisesRegex(ValueError, 'distinct'):
            measure(ref,test,ref.window(),test.window())
        ref = self.take('empty2', (0,0,.3,.3), mutate=clear_first)
        with self.assertRaisesRegex(ValueError, 'confirmed'):
            measure(ref,test,ref.window(),test.window())

    def test_invalid(self):
        from turn_visibility import Sight, measure
        for i, (row, col, value) in enumerate(((1,0,1),(1,3,220),(0,5,0),(1,16,0),
                                                (0,103,2),(3,1,1),(2,40,np.nan),(1,38,1))):
            with self.assertRaises(ValueError):
                self.take('bad'+str(i), mutate=lambda m,d: m.__setitem__((row,col),value))
        with self.assertRaises(ValueError):
            self.take('nan', mutate=lambda m,d:d.__setitem__((1,0,0,0),np.nan))
        ref = self.take('check')
        test = self.take('drift',mutate=lambda m,d:m.__setitem__((1,45),.3))
        with self.assertRaisesRegex(ValueError, 'stationary'):
            measure(ref,test,ref.window(),test.window())
        broken = Path(self.tmp.name)/'short'
        broken.with_suffix('.txt').write_bytes((broken.parent/'check.txt').read_bytes())
        broken.with_suffix('.bin').write_bytes(bytes(100))
        with self.assertRaisesRegex(ValueError, 'paired'):
            Sight(broken)


class PhaseTests(TestCase):
    def test_independent_clock_changes(self):
        import camera_phases as phases
        rows=np.rec.fromrecords([(0.,1,1,3),(9.,1,2,3),(17.,3,2,3),(40.,4,4,3),
                                 (50.,4,5,1),(53.,5,5,3),(82.,6,6,3)],
                                names='at,seq,tick,phase')
        r=phases.opportunities(rows,0,89,(3,))
        self.assertEqual([r[k] for k in ('reads','duplicate','skipped','repeated','opportunities')],
                         [6,1,1,1,3])
        self.assertEqual(r['maximum'],29.)
        # Reading the same pose early can also lose an opportunity.
        self.assertEqual(phases.opportunities(rows,0,89,(1,3))['opportunities'],2)
        rows['seq'][-1]=0
        with self.assertRaisesRegex(ValueError,'Clock reset'):
            phases.opportunities(rows,0,89,(3,))


class PressureTests(TestCase):
    def test_refused_views(self):
        import history_pressure as hp
        pictures=np.zeros((7,104))
        pictures[:,0]=np.arange(7)
        pictures[:,1]=np.arange(7)*10
        pictures[:,2]=[1,2,2,3,4,5,6]
        pictures[:,5]=1
        pictures[:,103]=3
        pictures[:,51:53]=[900,200*1024]
        pictures[:,55]=260*1024
        pictures[:,68]=1
        pictures[:,70:73]=[1200,230,2]
        pictures[4,78:87:4]=1     # all three wide slots taken
        pictures[5,70]=3000      # draw budget exhausted
        rows=np.rec.fromrecords([(n,10*n-12,230,1,int(n==6),500*hp.MIB,(170 if n==2 else 385)*hp.MIB,0)
                                 for n in range(1,7)],
                               names='scene,start,eligible,distinct,admitted,kept,shared,lost')
        count,sizes=hp.measure(pictures,rows,0,60)
        self.assertEqual(count,4)
        np.testing.assert_array_equal(hp.offers_in_window(pictures,rows,0,60)[1],[1,3])
        pictures[1,72]=1
        with self.assertRaisesRegex(ValueError,'wide offers'):
            hp.measure(pictures,rows,0,60)
        pictures[1,72]=2
        np.testing.assert_allclose(sizes,[630,845],atol=.002)
        self.assertEqual([int(np.sum(sizes<=c)) for c in hp.TIERS],[0,1,2])
        with self.assertRaisesRegex(ValueError,'incomplete'):
            hp.measure(pictures,rows,0,70)
        with self.assertRaisesRegex(ValueError,'recording'):
            hp.measure(pictures,rows[2:],0,60)
        rows['lost'][-1]=1
        with self.assertRaisesRegex(ValueError,'unordered'):
            hp.measure(pictures,rows,0,60)


class TransferTests(TestCase):
    def one(self):
        import scene_path as path
        def rec(name, rows):
            return np.rec.fromrecords(rows, names=path.INPUTS[name].replace(' ', ','))
        t=rec('transfers',[(n, n%2, 1, *[10.*n+j for j in range(9)]) for n in (1,2,3)])
        b=rec('builders',[(n,10.*n+9,10.*n+10) for n in (1,2,3)])
        a=rec('adoptions',[(n,10.*n+11) for n in (1,2,3)])
        p=rec('pairs',[(n+1,1+n//2,1,22.,1800.,22.+n*5) for n in range(6)])
        return t,b,a,p

    def test_one_link_per_new_scene(self):
        import scene_path as path
        t,b,a,p=self.one()
        r=path.summary(t,b,a,p,20.,50.)
        self.assertEqual([r[k] for k in ('frames','changes','joined','timed','secondary')],[6,2,2,2,1])
        self.assertEqual(r['total'],12.)
        np.testing.assert_allclose(r['stages'],np.ones(len(path.STEPS)))
        t['gpu'][1]=0
        self.assertEqual(path.summary(t,b,a,p,20.,50.)['timed'],1)
        t['gpu'][1]=15.
        with self.assertRaisesRegex(ValueError,'Backwards'):
            path.summary(t,b,a,p,20.,50.)
        self.assertEqual(path.summary(t,b[2:],a,p,20.,50.)['joined'],1)

    def test_discontinuities(self):
        import scene_path as path
        for which,key in [(0,'scene'),(1,'scene'),(2,'scene'),(3,'generation'),(3,'frame'),(3,'end')]:
            rows=self.one()
            rows[which][key][1]=0
            with self.assertRaises(ValueError):
                path.summary(*rows,20.,50.)


if __name__=='__main__':
    with warnings.catch_warnings():
        warnings.simplefilter('error',ResourceWarning)
        main()
