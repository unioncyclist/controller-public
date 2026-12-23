import unittest
import windows_hid as h

class SelectionTests(unittest.TestCase):
    def device(self, **changes):
        d=dict(path='hid#vid_3837&pid_200e&mi_01#example',vid=0x3837,pid=0x200e,
               usage_page=1,usage=0,input_length=65,output_length=65)
        d.update(changes)
        return d

    def test_actual_keyboard_control_collection_is_selected(self):
        target=self.device()
        self.assertEqual(h.select_control([self.device(path='hid#vid_3837&pid_200e&mi_00#kbd',usage=6),target]),target)

    def test_ambiguous_or_nonmatching_devices_are_rejected(self):
        for ds in [[],[self.device(),self.device()], [self.device(vid=0x1234)],
                   [self.device(usage=6)], [self.device(input_length=64)],
                   [self.device(path='hid#vid_1234&pid_200e&mi_01#example')]]:
            with self.subTest(ds=ds),self.assertRaises(RuntimeError): h.select_control(ds)

if __name__=='__main__': unittest.main()
