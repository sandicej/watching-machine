// Served at http://<esp-ip>/ by photo_capture.ino
#pragma once
#include <pgmspace.h>

// Aiming page: the live image reloads as soon as the previous one has arrived
const char INDEX_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width">
<title>watching-machine camera</title>
<style>
body{font-family:sans-serif;margin:8px;background:#111;color:#ddd}
img{max-width:100%;display:block;margin:4px 0 16px}
input[type=number]{width:5em}td{padding:2px 6px}
a{color:#8cf}
</style></head><body>
<p><a href="/gallery">all photos on SD card</a> | <a href="/status">status</a> | <a href="/update">firmware update</a></p>
<h3>Live <small id="st"></small></h3>
<label><input type="checkbox" id="run" checked> auto refresh</label>
<img id="live" alt="live">
<h3>Camera settings</h3>
<p><small>Applied immediately and saved on the board. Auto exposure needs a few frames to settle.</small></p>
<form method="post" action="/settings"><table>%SETTINGS%</table>
<button>Apply and save</button></form>
<form method="post" action="/settings" onsubmit="return confirm('Restore camera defaults and reboot?')">
<input type="hidden" name="reset" value="1"><button>Restore defaults</button></form>
<h3>Last saved to SD <small id="name">%LAST%</small></h3>
<a href="/last" target="_blank"><img src="/last" alt="no photo saved yet"></a>
<script>
const img=document.getElementById('live'),st=document.getElementById('st'),run=document.getElementById('run');
function next(){ if(run.checked){ st.textContent='loading...'; img.src='/photo?t='+Date.now(); } else setTimeout(next,500); }
img.onload=()=>{ st.textContent=new Date().toLocaleTimeString(); setTimeout(next,300); };
img.onerror=()=>{ st.textContent='error, retrying'; setTimeout(next,2000); };
next();
</script></body></html>)HTML";
