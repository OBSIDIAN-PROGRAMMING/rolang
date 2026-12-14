package main
import ( "fmt"; "regexp"; "strings" )
func main(){
  text:=strings.Repeat("abc123def456ghi789jkl012",150)
  re:=regexp.MustCompile("[0-9]+")
  var total,lens int64
  for i:=0;i<3000;i++ {
    found:=re.FindAllString(text,-1)
    total+=int64(len(found))
    for _,f:=range found { lens+=int64(len(f)) }
  }
  fmt.Printf("total=%d lens=%d\n", total, lens)
}
