package main
import ( "fmt"; "path/filepath"; "strings" )
func main(){
  var t int64
  for i:=0;i<600000;i++ {
    joined:=filepath.Join("/tmp/a/b", fmt.Sprintf("file%d.txt", i))
    dir:=filepath.Dir(joined)
    base:=filepath.Base(joined)
    t+=int64(len(joined)+len(dir)+len(base))
    _ = strings.TrimSpace
  }
  fmt.Printf("t=%d\n", t)
}
