package main
import ( "io"; "net"; "os" )
func main(){
  ln,_:=net.Listen("tcp","127.0.0.1:"+os.Args[1])
  c,_:=ln.Accept()
  io.Copy(c,c)
  c.Close(); ln.Close()
}
