import socket, sys
port = int(sys.argv[1])
srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("127.0.0.1", port))
srv.listen(4)
c, _ = srv.accept()
while True:
    data = c.recv(16384)
    if not data:
        break
    c.sendall(data)
c.close()
srv.close()
