import ssl
import unittest
import urllib.error
from unittest.mock import Mock, patch

from media_services import classic_core


class CtdbTlsTests(unittest.TestCase):
    def test_ctdb_certificate_failure_is_actionable_and_has_no_insecure_retry(self):
        core = classic_core()
        opener = Mock()
        failure = ssl.SSLCertVerificationError(1, "Hostname mismatch")
        opener.open.side_effect = urllib.error.URLError(failure)
        with patch.object(core.urllib.request, "build_opener", return_value=opener), \
             patch.object(core.urllib.request, "urlopen") as direct:
            with self.assertRaisesRegex(RuntimeError, "CTDB server TLS certificate.*explicitly disable CTDB"):
                core.query_ctdb("0:150:300")
            self.assertEqual(opener.open.call_count, 1)
            self.assertTrue(opener.open.call_args.args[0].full_url.startswith("https://db.cuetools.net/"))
            direct.assert_not_called()

    def test_non_certificate_failure_preserves_original_error(self):
        core = classic_core()
        failure = urllib.error.URLError("connection refused")
        opener = Mock()
        opener.open.side_effect = failure
        with patch.object(core.urllib.request, "build_opener", return_value=opener):
            with self.assertRaises(urllib.error.URLError) as caught:
                core.query_ctdb("0:150:300")
        self.assertIs(caught.exception, failure)


if __name__ == "__main__":
    unittest.main()
