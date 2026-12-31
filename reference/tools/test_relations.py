"""Index and evidence tests using a tiny invented graph. No local recordings."""
import sqlite3
import unittest
import relations
from lookup import item,affected
from veil import scan

def corpus():
    ref=dict(path='src/demo.cpp',pin='P',lines='1-3',blob='blob',key='a',
             spans=[dict(first=1,last=3,hash='bits',url='https://example.org')])
    claim=dict(id='EG-01/why',key='why',section='One thing',text='Read the timeout',kind='CHECK',keys=['a'])
    page=dict(id='EG-01',title='A case',tags=['timeout'],scope='rig',volume='EG',side='inside',layer='evidence',
              links=[],claims=[claim],anchors={'a':ref},questions=['Q-001'])
    step=dict(sequence='1',origin='host',target='game',edge='observe',join='issue',label='Step',
              condition='Read one clock',proof=['EG-01/why'],interface=[])
    return dict(publication=dict(document='2.0.0',contentId='abc',sealed=True,baselinePin='P'),
                edition={'sources':{'P':dict(revision='base',label='sample')}},
                volumes={'EG':dict(section='Cases',focus='Look here')},pages={'EG-01':page},
                questions={'Q-001':dict(question='When?',answer='Unknown',avoid='Do not assume',terms='clock',priority='0',
                    state='open',gap='Need clock',minimum='replay',decision='Verify',topics=['EG-01'],evidence=['EG-01/why'])},
                diagrams={'FLOW':dict(title='An edge',reading='Not a duration',scope='rig',steps=[step])},
                interfaces={},events={},web={})

class Graph(unittest.TestCase):
    def test_cross(self):
        d=corpus()
        c=relations.construct(d,[])
        self.addCleanup(c.close)
        self.assertEqual(relations.verify(c,d)['step'],1)
        self.assertEqual(c.execute('SELECT pin,claim,question FROM impact').fetchall(),[('P','EG-01/why','Q-001')])
        self.assertEqual(c.execute("SELECT dst FROM edge WHERE src='FLOW@1'").fetchall(),[('EG-01/why',)])
        self.assertEqual(c.execute("SELECT count(*) FROM search WHERE search MATCH 'timeout'").fetchone(),(2,))
        self.assertEqual(item(d,'FLOW@1')[1]['join'],'issue')
        self.assertEqual(item(d,'FLOW@0'),('',{}))
        self.assertEqual(item(d,'EG-01/why')[1]['proof'][0]['pin'],'P')
        self.assertEqual(list(affected(d,'demo.cpp:2'))[0]['questions'],['Q-001'])
        self.assertFalse(list(affected(d,'demo.cpp:4')))
    def test_dangling(self):
        d=corpus()
        d['questions']['Q-001']['evidence']=['EG-01/unknown']
        with self.assertRaises(sqlite3.IntegrityError):relations.construct(d,[])
    def test_bad_closure(self):
        f=b'window-shapes-v2\nF 1 20 0 0 1\nM 1 1440 1440 87 1 1440 1440 87\nend 2 1\n'
        self.assertEqual(scan(f)[0]['frames'],1)
        for invalid in [f.replace(b'end 2 1',b'end 1 1'),f.replace(b'F 1 20 0 0',b'F 1 20 0 1'),
                        f.replace(b'v2',b'v3'),f.replace(b'87 1',b'87 2'),f+b'suffix']:
            with self.assertRaises(ValueError):scan(invalid)
if __name__=='__main__':unittest.main()
