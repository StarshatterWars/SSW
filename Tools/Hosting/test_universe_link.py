"""Exercise the private local universe read allowlist without external traffic."""
import http.client
import threading
from unittest.mock import Mock
from economy_link import Listener, Local

with Listener(("127.0.0.1", 0), Local) as server:
    server.host = "%s:%s" % server.server_address
    server.tls = None
    server.bearer = "Bearer fixture"
    server.link = Mock()
    server.link.request.return_value = (200, b"{}")
    worker = threading.Thread(target=server.serve_forever, daemon=True)
    worker.start()
    try:
        for path, code in [("", 200), ("?catalogVersion=fv1-45", 200),
                           ("/catalog/index", 200), ("/catalog/0123456789abcdef", 200),
                           ("/catalog/../../status", 404), ("/definitions",404),
                           ("/systems/Janus", 200), ("/systems/../snapshot", 404),
                           ("/systems/%2F", 404), ("?other=x", 404), ("/snapshot", 404)]:
            for auth in (False, True):
                client = http.client.HTTPConnection(*server.server_address, timeout=3)
                client.request("GET", "/v1/universe"+path,
                               headers={"Authorization":server.bearer} if auth else {})
                response = client.getresponse()
                assert response.status == (403 if code == 200 and not auth else code), path
                response.read()
                client.close()
        assert server.link.request.call_count == 5
    finally:
        server.shutdown()
        worker.join()
print("22 local universe gateway checks passed")
