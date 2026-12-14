package main
import ( "fmt"; "os" )
func main(){
  for i:=0;i<200000;i++ { fmt.Fprintf(os.Stderr,"error[file]: bad %d %d\n", i, i) }
}
