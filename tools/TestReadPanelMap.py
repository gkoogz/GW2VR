import unittest
from ReadPanelMap import HEADER,SHAPE,decode,stats,common

def frame(n=1,side=2):
    h=HEADER.pack(0x314d5047,1,n,18,19,side,2,76,1,550*n,18,19,0,1,2,0)
    r=SHAPE.pack(8201,8196,8213,8217,*([8192]*4),64,32,56,1)
    return h+bytes(range(64))+r

class Maps(unittest.TestCase):
    def test_roundtrip(self):
        a,b=decode(frame()+frame(2))
        self.assertEqual(b['seq'],2)
        self.assertEqual(stats(a)['gameMismatch'],136)
        self.assertEqual(stats(a,(16,16,18,19))['base'],52)
        self.assertEqual(common(a),[((12,21,64,32,1),1)])
    def test_tail(self):
        self.assertEqual(len(decode(frame()+frame(2)[:-1],True)),1)
        self.assertEqual(len(decode(frame()+frame(2)[:14],True)),1)
    def test_refusal(self):
        for raw in (frame(2),frame(side=1),frame()[:-1],frame()[:21],frame()+frame(),frame()[:-1]+b'\x08'):
            with self.assertRaises(ValueError):
                decode(raw)
if __name__=='__main__':
    unittest.main()
