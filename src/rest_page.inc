R"page(<!doctype html>
<html lang=en><meta charset=utf-8><meta name=viewport content="width=device-width">
<title>MZPico: send files</title>
<style>
body{font:16px system-ui,sans-serif;max-width:36em;margin:2em auto;padding:0 1em;background:#113;color:#eee}
#drop{border:2px dashed #88a;border-radius:8px;padding:2.5em 1em;text-align:center;margin:1em 0}
#drop.on{background:#225}
#code{font-size:1.4em;width:4em;text-align:center}
li{margin:.3em 0}.bad{color:#f99}.ok{color:#9f9}
</style>
<h1>Send files to the MZ-800</h1>
<p>On the MZ-800 open Setup, page <b>Receive</b>, and press <b>Start</b>. It shows a code:
<input id=code inputmode=numeric maxlength=4 autocomplete=off aria-label=Code>
<div id=drop>Drop files here, or <input id=pick type=file multiple aria-label="Pick files"></div>
<ul id=list></ul>
<script>
const $=i=>document.getElementById(i),queue=[];let busy=0
const clean=n=>n.normalize("NFD").replace(/[\u0300-\u036f]/g,"").replace(/[^ -~]|["*\/:<>?\\|]/g,"_")
function send(how,name,args,body,li){return new Promise(done=>{
const x=new XMLHttpRequest;x.open(how,"/api/receive?name="+encodeURIComponent(name)+args)
x.setRequestHeader("X-MZPico","1");x.setRequestHeader("X-Code",$("code").value.trim())
x.upload.onprogress=e=>{if(body)li.textContent=name+": "+Math.floor(e.loaded*100/(e.total||1))+"%"}
x.onload=()=>{try{done(JSON.parse(x.responseText))}catch(e){done({result:"failed",text:"Not understood"})}}
x.onerror=()=>done({result:"failed",text:"The connection to the card was lost"})
x.send(body)})}
async function one(f,li){const name=clean(f.name);let more=""
let r=await send("POST",name,"&size="+f.size,null,li)
if(r.result=="exists"){if(!confirm(name+" is there already. Replace it?"))return{text:"skipped"}
more="&replace=1";r=await send("POST",name,"&size="+f.size+more,null,li)}
return r.result=="ok"?send("PUT",name,more,f,li):r}
async function work(){if(busy)return;busy=1
while(queue.length){const[f,li]=queue.shift(),r=await one(f,li)
li.textContent=clean(f.name)+": "+r.text;li.className=r.result=="ok"?"ok":"bad"
if(r.result=="code"||r.result=="closed"){for(const[g,l]of queue.splice(0)){l.textContent=clean(g.name)+": not sent";l.className="bad"}$("code").select()}}
busy=0}
function add(files){for(const f of files){const li=document.createElement("li");li.textContent=clean(f.name)+": waiting"
$("list").append(li);queue.push([f,li])}work()}
$("pick").onchange=e=>{add([...e.target.files]);e.target.value=""}
const d=$("drop")
ondragover=e=>{e.preventDefault();d.className="on"}
ondragleave=()=>d.className=""
ondrop=e=>{e.preventDefault();d.className="";add([...e.dataTransfer.files])}
$("code").focus()
</script>
)page"
