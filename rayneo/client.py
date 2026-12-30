"""Local transport for KWin and RayNeo Desktop. No external service."""
import json,os,socket,sys
def request(method,data=None):
    with socket.socket(socket.AF_UNIX,socket.SOCK_STREAM) as s:
        s.settimeout(.65)
        s.connect(os.environ['XDG_RUNTIME_DIR']+'/rayneo-desktop/control.sock')
        s.sendall(json.dumps(dict(method=method,data=data or {})).encode()+b'\n')
        with s.makefile('rb') as r: return json.loads(r.readline(16384))
if __name__=='__main__':
    method=os.getenv('BREEZY_METHOD') or sys.argv[1]
    raw=os.getenv('BREEZY_PAYLOAD') or (sys.argv[2] if len(sys.argv)>2 else '{}')
    try: print(json.dumps(request(method,json.loads(raw)),ensure_ascii=False))
    except (OSError,ValueError): sys.exit(1)
