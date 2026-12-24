"use strict";
const q = id => document.getElementById(id);
const pad = n => String(n).padStart(2, "0");
const runs = window.runs;
let active = 0, index = 3, slot = 0, view = "marked";
const folder = () => "14-联机实测/" + runs[active].key + "/";
const all = runs.flatMap(r => r.trays);
const returned = all.filter(t => !t.dest).length;
q("total").innerHTML = [[all.length,"盘"], [all.reduce((n,t) => n+t.slots.length,0),"张原图"],
    [returned,"盘回线","ok"], [all.length-returned,"盘暂存","ng"]].map(([n,title,c]) =>
    '<span class="'+(c||'')+'"><b>'+n+'</b>'+title+'</span>').join("");
function choices(id, options, selection, change) {
    const host = q(id);
    const focused = host.contains(document.activeElement);
    host.replaceChildren();
    options.forEach(([title, label, color],i) => {
        const btn = document.createElement("button");
        btn.setAttribute("aria-pressed", i===selection);
        if(label) btn.setAttribute("aria-label", label);
        btn.className=color||"";
        btn.innerHTML=title;
        btn.onclick=()=>change(i);
        host.append(btn);
    });
    if(focused) host.children[selection].focus({preventScroll:true});
}
function product(i,initialSlot,initialView) {
    active=i;
    const r=runs[i], root=folder();
    choices("products",runs.map(p=>[p.name+"<small>"+p.count+" 张 / 盘</small>"]),active,product);
    q("runTitle").textContent=r.name+"　·　"+r.trays.length+" 盘";
    q("batch").textContent="PLC 批次 "+r.batch+"　/　"+r.count*r.trays.length+" 张";
    q("machine").href=root+"stage.png";
    q("links").replaceChildren();
    for(const [file,caption] of Object.entries({"results.csv":"整盘结果","slots.csv":"逐槽明细","measurements.csv":"尺寸数据",
        "findings.csv":"缺陷位置","placements.csv":"分拣回执","positions.txt":"落点坐标","trace.csv":"PLC 通信记录"})){
        const a=document.createElement("a");
        a.textContent=caption; a.href=root+file; a.target="_blank";a.rel="noopener";q("links").append(a);
    }
    tray(index,initialSlot,initialView);
}
function where(t) { return t.dest ? "NG 台 "+pad(t.dest)+" 位" : "回输送带"; }
function tray(i,initialSlot,initialView) {
    index=i;
    const r=runs[active], t=r.trays[index], ng=t.slots.filter(s=>s.v==="NG");
    choices("trays",r.trays.map(x=>['<b>'+x.id+' 盘</b><strong class="'+x.verdict.toLowerCase()+'">'+x.verdict+'</strong><small>'+where(x)+'</small>']),index,tray);
    q("slots").style.setProperty("--cols",r.cols);
    q("mapTitle").textContent=t.id+" 盘　/　"+(ng.length ? "NG 槽 "+ng.map(s=>pad(s.n)).join("、") : "全部合格");
    q("flow").innerHTML='<span>'+t.id+' 盘拍齐 <strong>'+r.count+' / '+r.count+'</strong> 张</span><span>载台回零，夹紧保持</span>'+
        '<span>整盘判定 <b class="'+t.verdict.toLowerCase()+'">'+t.verdict+'</b></span><span>'+where(t)+'</span>'+
        '<small>最终坐标 ('+t.coords.join(", ")+') mm</small>';
    select(initialSlot ?? (ng.length ? ng[0].n-1 : 0),initialView);
}
function select(i,initialView) {
    slot=i;
    const t=runs[active].trays[index], current=t.slots[i];
    choices("slots",t.slots.map(s=>[pad(s.n),"槽 "+s.n+" "+s.v+" "+s.why,s.v.toLowerCase()]),slot,select);
    const message=current.v==="OK" ? "外观及尺寸合格" : current.why;
    q("diagnosis").innerHTML='<b class="'+current.v.toLowerCase()+'">'+pad(current.n)+' 槽　'+current.v+'</b>　'+message+
      current.find.map(f=>"<small>标注中心 ("+f[1].toFixed(1)+", "+f[2].toFixed(1)+") px</small>").join("");
    q("metrics").hidden=!current.mm.length;
    q("metrics").tBodies[0].innerHTML=current.mm.map(([item,value,low,high,result])=>{
        const color=result.toLowerCase(), v=value==null ? "无法量测" : value.toFixed(3);
        return '<tr><td>'+item+'</td><td class="'+color+'">'+v+'</td><td>'+low.toFixed(3)+' – '+high.toFixed(3)+'</td><td class="'+color+'">'+result+'</td></tr>';
    }).join("");
    picture(initialView ?? (view==="raw" ? view : "marked"));
}
function picture(v) {
    view=v;
    const r=runs[active], t=r.trays[index], name="slot_"+pad(slot+1);
    const unit=t.id+" 盘　/　槽 "+pad(slot+1);
    const paths={
        marked:["marked/"+t.tray+"/"+name+"_marked.png",unit,"OpenCV 标注图"],
        raw:["raw/"+t.tray+"/"+name+".png",unit,"Webots 相机原图"],
        ui:["ui.png","上位机验收截图","本批检测结束时的窗口，截图内选中项固定"],
        sorted:["sorted.png","机械臂分拣完成","本批六盘处理完毕后的工位"]
    };
    const [path,title,caption]=paths[view];
    q("current").textContent=title;
    const src=folder()+path;
    for(const b of document.querySelectorAll("[data-view]"))b.setAttribute("aria-pressed",b.dataset.view===v);
    const img=q("full");
    img.alt=r.name+" · "+title+" · "+caption;
    q("photo").href=q("original").href=src;
    q("caption").textContent=caption;
    img.onload=()=>q("caption").textContent=caption+"　"+img.naturalWidth+" × "+img.naturalHeight;
    img.onerror=()=>q("caption").textContent="图片加载失败，请检查同级的 14-联机实测 目录";
    img.src=src;
    history.replaceState(null,"","#"+r.key+"/"+t.id+"/"+pad(slot+1)+"/"+view);
}
for(const b of document.querySelectorAll("[data-view]")) b.onclick=()=>picture(b.dataset.view);
const [key,letter,number,style]=location.hash.slice(1).split("/");
const pos=runs.findIndex(r=>r.key===key);
if(pos>=0 && /^[A-F]$/.test(letter||"")) index=letter.charCodeAt(0)-65;
const initialSlot=pos>=0 && Number.isInteger(+number) && +number>=1 && +number<=runs[pos].count ? +number-1 : undefined;
const initialView=["ui","sorted","marked","raw"].includes(style) ? style : "marked";
product(Math.max(pos,0),initialSlot,initialView);
