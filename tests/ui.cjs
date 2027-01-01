// Exercise the embedded page with an in-memory DOM and mocked device transport.
const assert = require('node:assert/strict')
const vm = require('node:vm')
const fs = require('node:fs')
require('node:child_process').execFileSync('python3',['scripts/embed.py'])
const html = fs.readFileSync('include/ui.generated.h','utf8')
assert.match(html,/src="data:image\/svg\+xml;base64,/)
const translations = JSON.parse(fs.readFileSync('web/zh.json','utf8'))
for(const [,label] of html.matchAll(/ data-i18n>([^<]+)</g))assert.ok(translations[label],label)
// Keep firmware messages used by the dashboard in the translation catalog.
for(const file of ['src/main.cpp','src/wifi_setup.h']){
  for(const line of fs.readFileSync(file,'utf8').split('\n')){
    if(!/return (message\(|fail\(|")|\b(?:notice|error) = /.test(line))continue
    for(const [,message] of line.matchAll(/"([A-Z][^"]* [^"]*)"/g)){
      assert.ok(translations[message],message)
    }
  }
}
for(const [source,translation] of Object.entries(translations)){
  const placeholders=text=>(text.match(/\{\w+\}/g)||[]).sort()
  assert.deepEqual(placeholders(translation),placeholders(source),source)
}
const script = html.match(/<script>([\s\S]*)<\/script>/)[1]
function element() {
  const nodes = {}
  return {
    children:[], dataset:{}, classList:{toggle(){}},
    querySelector(key){return nodes[key]??=element()},
    querySelectorAll(){return []},
    replaceChildren(){this.children=[]},
    append(...children){this.children.push(...children)},
    focus(){}, setAttribute(name,value){this[name]=value},
    reset(){}, showModal(){this.open=true}, close(){this.open=false}
  }
}
const elements = Object.fromEntries([...html.matchAll(/ id="(\w+)"/g)].map(m=>[m[1],element()]))
elements.card.content={firstElementChild:{cloneNode:element}}
const state={setup:true,phase:'scanning',online:false,learning:-1,phones:[],revision:1,limit:8,rf:-1}
elements.lost.hidden=true
const storage=new Map()
let request, question
const ctx=vm.createContext({
  document:{documentElement:{},querySelectorAll:()=>[],getElementById:id=>elements[id],createElement:element},
  navigator:{language:'zh-CN'},
  localStorage:{getItem:k=>storage.get(k),setItem:(k,v)=>storage.set(k,v)},
  fetch:async(url,opts)=>{
    if(url==='/api/state') return {ok:true,json:async()=>state}
    assert.equal(url,'/api/change')
    request=opts
    return {ok:true,text:async()=>'Phone added.'}
  },
  setTimeout(){},clearTimeout(){},AbortSignal,URLSearchParams,confirm:text=>{question=text;return false}
})
vm.runInContext(script, ctx)
async function test(){
  await ctx.poll()
  assert.equal(elements.wifi.hidden,false)
  const network = {ssid:'Café + 2.4G',rssi:-47,open:false}
  Object.assign(state,{phase:'scanning',networks:[]})
  ctx.render(state)
  assert.equal(elements.rescan.disabled,true)
  assert.equal(elements.nearby.children.length,0)
  state.phase='ready'
  ctx.render(state)
  assert.match(elements.nearby.children[0].textContent,/未发现网络/)
  state.networks=[network]
  ctx.render(state)
  elements.nearby.children[0].onclick()
  assert.equal(elements.wifiPass.required,true)
  elements.wifiPass.value='sample-only'
  ctx.render(state)
  assert.equal(elements.wifiPass.value,'sample-only')
  state.phase='joining'
  ctx.render(state)
  assert.equal(elements.saved.hidden,true)
  assert.equal(elements.network.hidden,true)
  state.phase='failed'
  state.error='Wi-Fi authentication failed. Check your password and router security settings.'
  ctx.render(state)
  assert.equal(elements.network.hidden,false)
  assert.match(elements.wifiError.textContent,/认证未通过/)
  elements.language.onclick()
  assert.equal(ctx.document.documentElement.lang,'en')
  assert.equal(elements.wifiError.textContent,state.error)
  assert.equal(elements.nearby.children[0].children[1].textContent,'Strong')
  assert.equal(ctx.initialLanguage(),'en')
  elements.language.onclick()
  assert.equal(ctx.document.documentElement.lang,'zh-CN')
  assert.equal(elements.wifiPass.value,'sample-only')
  state.phase='connected'
  state.error=''
  state.address='192.0.2.17'
  state.target=network.ssid
  ctx.render(state)
  assert.equal(elements.saved.hidden,false)
  assert.equal(elements.direct.href,'http://192.0.2.17/')
  assert.equal(elements.wifiPass.value,'')
  elements.language.onclick()
  assert.equal(elements.connectedTo.textContent,'Connected to “'+network.ssid+'”.')
  assert.equal(elements.direct.href,'http://192.0.2.17/')
  elements.language.onclick()
  Object.assign(state,{setup:false,online:true,ssid:'Test',ip:'192.0.2.1',uptime:200})
  ctx.render(state)
  assert.equal(elements.empty.hidden,false)
  assert.equal(elements.home.hidden,false)
  elements.add.onclick()
  assert.equal(elements.modal.open,true)
  await ctx.change('add',{name:'A',key:'dummy'})
  assert.equal(request.method,'POST')
  assert.equal(request.headers['X-Finder'],'1')
  assert.equal(request.body.get('key'),'dummy')
  assert.equal(elements.modal.open,false)
  state.phones=[{id:0,name:'<b>A</b>',paired:false},{id:1,name:'B',paired:true,result:200,age:2}]
  state.learning=0
  state.seconds=25
  ctx.render(state)
  assert.match(elements.hint.textContent,/25 秒/)
  assert.equal(elements.add.disabled,true)
  assert.equal(elements.list.children[0].querySelector('h2').textContent,'<b>A</b>')
  assert.match(elements.list.children[1].querySelector('.result').textContent,/Bark 已受理/)
  elements.language.onclick()
  assert.match(elements.hint.textContent,/25 s/)
  assert.equal(elements.list.children[0].querySelector('.binding').textContent,'Pair button')
  assert.equal(elements.list.children[1].querySelector('.result').textContent,'Accepted by Bark · 2 s ago')
  assert.equal(elements.toast.textContent,'Phone added.')
  state.notice='Button paired'
  state.pairedName=state.phones[0].name
  state.learning=-1
  state.phones[0].paired=true
  state.phones[0].result=-1
  ctx.render(state)
  assert.equal(elements.pair.hidden,true)
  assert.equal(elements.list.children[0].querySelector('.binding').dataset.op,'unbind')
  assert.match(elements.list.children[0].querySelector('.result').textContent,/TLS/)
  assert.equal(elements.notice.textContent,'Button paired with “<b>A</b>”.')
  elements.list.onclick({target:{dataset:{op:'test'},closest:()=>elements.list.children[0]}})
  assert.match(question,/full volume/)
  assert.equal(request.body.get('op'),'add')
  ctx.showLost()
  elements.language.onclick()
  assert.equal(elements.lost.hidden,false)
  assert.match(elements.lost.textContent,/无法连接/)
  assert.match(elements.notice.textContent,/已配对/)
  storage.clear()
  ctx.navigator.language='en-US'
  assert.equal(ctx.initialLanguage(),'en')
  ctx.localStorage.getItem=()=>{throw Error('disabled')}
  assert.equal(ctx.initialLanguage(),'en')
  state.phones=[]
  ctx.render(state)
  assert.equal(elements.list.children.length,0)
  assert.equal(elements.empty.hidden,false)
  console.log('UI smoke test passed')
}
test().catch(error=>{console.error(error);process.exitCode=1})
