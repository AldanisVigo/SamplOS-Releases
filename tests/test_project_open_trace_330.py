import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp'

class ProjectOpenTraceTests(unittest.TestCase):
    def test_persistent_trace_records_button_and_service(self):
        source = read_app_sources(SOURCE)
        session = SOURCE.with_name('opensampl_project_session.cpp').read_text()
        self.assertIn('opensampl-project-open.log', session)
        for marker in ('BUTTON OPEN ', 'SERVICE START ', 'SERVICE FAILED ', 'SERVICE SUCCESS '):
            self.assertIn(marker, source)

    def test_trace_records_stage_before_decode(self):
        source = SOURCE.with_name('opensampl_project_load.cpp').read_text()
        self.assertIn('projectOpenTrace("STAGE "', source)
        self.assertLess(source.index('progress(45, "Restoring pad samples")'), source.index('restoredSamples[pad] = loadProjectPadSample(file, samples)'))

if __name__ == '__main__':
    unittest.main()
