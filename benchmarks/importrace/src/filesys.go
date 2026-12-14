package main
import ( "fmt"; "os"; "path/filepath" )
func main(){
  ents,_:=os.ReadDir(os.Args[1])
  var t int64; var n int64
  for rep:=0;rep<8;rep++ {
  for _,e:=range ents {
    data,_:=os.ReadFile(filepath.Join(os.Args[1], e.Name()))
    t+=int64(len(data)); if rep==0 { n++ }
  }
  }
  fmt.Printf("t=%d n=%d\n", t, n)
}
