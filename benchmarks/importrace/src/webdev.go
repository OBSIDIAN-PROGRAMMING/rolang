package main
import "fmt"
func main(){
  head:="<!DOCTYPE html>\n<html>\n<head>\n<meta charset=\"utf-8\">\n<style>\n"
  css:="#title { color: #e07a2f; }\n#btn { background: #2f7de0; color: #fff; }\n"
  mid1:="</style>\n</head>\n<body>\n"
  html:="<h1 id=\"title\">Hello from RoLang</h1>\n<button id=\"btn\">Click me</button>\n<p id=\"msg\">not clicked yet</p>\n"
  mid2:="</script>\n</body>\n</html>\n"
  js:="document.getElementById(\"btn\").addEventListener(\"click\", () => {\n    document.getElementById(\"msg\").textContent = \"clicked!\";\n});\n"
  pages:=make([]string,0,100000)
  for i:=0;i<100000;i++ { pages=append(pages, head+css+mid1+html+"<script>\n"+js+mid2) }
  var t int64
  for _,p:=range pages { t+=int64(len(p)) }
  fmt.Printf("t=%d\n", t)
}
