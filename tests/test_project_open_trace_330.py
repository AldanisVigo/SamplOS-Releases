import pathlib
import unittest

SOURCE = pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp'

class ProjectOpenTraceTests(unittest.TestCase):
    def test_persistent_trace_records_button_and_service(self):
        source = SOURCE.read_text()
        for marker in ('opensampl-project-open.log', 'BUTTON OPEN ', 'SERVICE START ', 'SERVICE FAILED ', 'SERVICE SUCCESS '):
            self.assertIn(marker, source)

    def test_trace_records_stage_before_decode(self):
        source = SOURCE.read_text()
        self.assertIn('projectOpenTrace("STAGE "', source)
        self.assertLess(source.index('progress(45, "Restoring pad samples")'), source.index('restoredSamples[pad] = decodeProjectPadWav(file)'))

if __name__ == '__main__':
    unittest.main()
