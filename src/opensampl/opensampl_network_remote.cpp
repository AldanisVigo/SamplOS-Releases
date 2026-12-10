// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"

#include <arpa/inet.h>
#include <cerrno>
#include <netinet/tcp.h>
#include <cstdio>
#include <poll.h>
#include <string_view>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {
constexpr char address[] = "192.168.155.1";
constexpr unsigned port = 8080;
constexpr int frameWidth = 320, frameHeight = 240;
constexpr size_t frameBytes = frameWidth * frameHeight * 3;
constexpr std::string_view host = "192.168.155.1:8080";
constexpr std::string_view origin = "http://192.168.155.1:8080";
constexpr std::string_view viewer = R"HTML(<!doctype html>
<meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>SamplOS Remote</title><style>
*{box-sizing:border-box}
body{font:16px system-ui;color:#f3eded;background:#181215;margin:0;min-height:100dvh;display:grid;grid-template-rows:auto minmax(0,1fr) auto;height:100dvh}
header,#controls{display:flex;flex-wrap:wrap;align-items:center;gap:8px;padding:8px 16px}
h1{font-size:18px;margin:0}#status{margin:0;font-size:14px}
#fullscreen{margin-left:auto}
#stage{position:relative;min-width:0;min-height:0;overflow:hidden;background:#100c0e}
#stage:fullscreen{width:100%;height:100%}
canvas{position:absolute;display:block;width:0;height:0;image-rendering:pixelated;touch-action:none}
button{background:#392427;color:inherit;border:1px solid #784348;border-radius:5px;padding:8px 12px}
</style>
<header>
<h1>SamplOS Remote</h1>
<p id="status" role="status">Waiting for the MPC display</p>
<button id="fullscreen" type="button" hidden>Full screen</button>
</header>
<main id="stage">
<canvas id="screen" width="320" height="240" aria-label="MPC display"></canvas>
</main>
<div id="controls">
<button data-key="1">B1</button><button data-key="2">B2</button><button data-key="3">B3</button>
<button data-key="e">Encoder</button><button data-key="p">Play</button><button data-key="s">Stop</button>
</div>
<script>
const screen=document.querySelector('#screen'), status=document.querySelector('#status');
const stage=document.querySelector('#stage'), fullscreen=document.querySelector('#fullscreen');
let request=Promise.resolve(), held=false, busy=false;
const frameWidth=320, frameHeight=240;
const source=document.createElement('canvas');
source.width=frameWidth;source.height=frameHeight;
const sourceContext=source.getContext('2d',{alpha:false});
const screenContext=screen.getContext('2d',{alpha:false});
const pixels=sourceContext.createImageData(frameWidth,frameHeight);
const frameBytes=frameWidth*frameHeight*3, buffer=new Uint8Array(frameBytes);
let hasFrame=false;
function paint(){
  if(!hasFrame) return;
  screenContext.imageSmoothingEnabled=false;
  screenContext.drawImage(source,0,0,screen.width,screen.height);
}
function sizeScreen(){
  const density=window.devicePixelRatio || 1;
  const bounds=stage.getBoundingClientRect();
  const fit=Math.min(bounds.width*density/frameWidth,bounds.height*density/frameHeight);
  const scale=fit >= 1 ? Math.floor(fit) : fit;
  const width=Math.max(1,Math.floor(frameWidth*scale));
  const height=Math.max(1,Math.floor(frameHeight*scale));
  const left=Math.round((bounds.left+bounds.width/2)*density-width/2);
  const top=Math.round((bounds.top+bounds.height/2)*density-height/2);
  screen.style.width=width/density+'px';
  screen.style.height=height/density+'px';
  screen.style.left=left/density-bounds.left+'px';
  screen.style.top=top/density-bounds.top+'px';
  if(screen.width!==width || screen.height!==height){
    screen.width=width;screen.height=height;
    paint();
  }
}
const resize=new ResizeObserver(sizeScreen);
resize.observe(stage);
window.addEventListener('resize',sizeScreen);
document.addEventListener('fullscreenchange',sizeScreen);
if(document.fullscreenEnabled){
  fullscreen.hidden=false;
  fullscreen.onclick=()=>stage.requestFullscreen().catch(()=>{fullscreen.textContent='Full screen unavailable';});
}
sizeScreen();
function draw(){
  for(let i=0,j=0;i<buffer.length;i+=3,j+=4){
    pixels.data[j]=buffer[i];pixels.data[j+1]=buffer[i+1];pixels.data[j+2]=buffer[i+2];pixels.data[j+3]=255;
  }
  sourceContext.putImageData(pixels,0,0);
  hasFrame=true;
  paint();
}
function send(action,x=0,y=0) {
  request=request.then(async()=>{
    const response=await fetch('/input/'+action+'/'+x+'/'+y,{method:'POST'});
    if(response.status===403) status.textContent='View mode. Select Control on the MPC to use input.';
  }).catch(()=>{status.textContent='Connection lost';});
}
async function frames(){
  try{
    const response=await fetch('/stream',{cache:'no-store'});
    if(!response.ok||!response.body) throw Error();
    const stream=response.body.getReader();
    let used=0;
    for(;;){
      const {done,value}=await stream.read();
      if(done) break;
      for(let i=0;i<value.length;){
        const count=Math.min(frameBytes-used,value.length-i);
        buffer.set(value.subarray(i,i+count),used);
        used+=count;i+=count;
        if(used===frameBytes){
          used=0;
          draw();
          if(status.textContent==='Waiting for the MPC display'||status.textContent==='Connection lost')
            status.textContent='Connected over USB';
        }
      }
    }
  }catch{}
  status.textContent='Connection lost';
  setTimeout(frames,350);
}
function point(event){
  const rect=screen.getBoundingClientRect();
  const limit=(n,max)=>Math.max(0,Math.min(max,Math.floor(n)));
  return [limit(320*(event.clientX-rect.left)/rect.width,319),limit(240*(event.clientY-rect.top)/rect.height,239)];
}
screen.onpointerdown=e=>{held=true;screen.setPointerCapture(e.pointerId);send('d',...point(e));};
screen.onpointermove=e=>{if(held&&!busy){busy=true;send('m',...point(e));request.finally(()=>busy=false);}};
function release(){if(held){held=false;send('u');}}
screen.onpointerup=release;screen.onpointercancel=release;window.onblur=release;
screen.addEventListener('wheel',e=>{e.preventDefault();send(e.deltaY>0?'n':'b');},{passive:false});
document.querySelectorAll('button[data-key]').forEach(button=>button.onclick=()=>send(button.dataset.key));
window.addEventListener('keydown',e=>{
  if(e.repeat||e.ctrlKey||e.metaKey||e.altKey||e.target.tagName==='BUTTON'||
     (e.key==='Escape' && document.fullscreenElement)) return;
  const key={Enter:'e',Escape:'s',' ':'p',ArrowLeft:'b',ArrowRight:'n',F1:'1',F2:'2',F3:'3'}[e.key];
  if(key){e.preventDefault();send(key);}
});
frames();
</script>)HTML";

std::string_view header(std::string_view request, std::string_view name) {
    size_t line = request.find("\r\n");
    while (line != std::string_view::npos && line + 2 < request.size()) {
        request.remove_prefix(line + 2);
        line = request.find("\r\n");
        const auto field = request.substr(0, line);
        if (field.empty()) break;
        if (field.size() > name.size() && field[name.size()] == ':' &&
            strncasecmp(field.data(), name.data(), name.size()) == 0) {
            auto value = field.substr(name.size() + 1);
            while (!value.empty() && value.front() == ' ') value.remove_prefix(1);
            return value;
        }
    }
    return {};
}

bool sendBytes(int socket, const void* data, size_t bytes) {
    auto* next = static_cast<const char*>(data);
    while (bytes) {
        const ssize_t sent = send(socket, next, bytes, MSG_NOSIGNAL);
        if (sent <= 0) return false;
        next += sent;
        bytes -= size_t(sent);
    }
    return true;
}

void reply(int socket, std::string_view status, std::string_view mime, const void* data = nullptr, size_t bytes = 0) {
    const auto prefix = "HTTP/1.1 " + std::string(status) +
        "\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff"
        "\r\nX-Frame-Options: DENY\r\nCross-Origin-Resource-Policy: same-origin\r\nContent-Type: " + std::string(mime) +
        "\r\nContent-Length: " + std::to_string(bytes) + "\r\n\r\n";
    if (sendBytes(socket, prefix.data(), prefix.size()) && bytes) sendBytes(socket, data, bytes);
}
}

void OpenSamplApp::startNetworkRemote() {
    if (!networkRemoteWorker.joinable()) networkRemoteWorker = std::thread([this] { runNetworkRemote(); });
}

void OpenSamplApp::stopNetworkRemote() {
    networkRemoteStop.store(true);
    if (networkRemoteWorker.joinable()) networkRemoteWorker.join();
}

void OpenSamplApp::offer_display_frame(const juce::Image& image) {
    if (!networkRemoteViewing.load() || !remoteMode.load()) return;
    const auto now = Clock::now();
    if (now < networkNextFrame) return;
    if (image.getWidth() != frameWidth || image.getHeight() != frameHeight) return;
    networkNextFrame = now + std::chrono::milliseconds(50);
    const juce::Image::BitmapData pixels(image, juce::Image::BitmapData::readOnly);
    auto frame = std::make_shared<juce::MemoryBlock>(frameBytes);
    auto* rgb = static_cast<uint8_t*>(frame->getData());
    for (int y = 0; y < frameHeight; ++y)
        for (int x = 0; x < frameWidth; ++x) {
            const auto colour = pixels.getPixelColour(x, y);
            *rgb++ = colour.getRed();
            *rgb++ = colour.getGreen();
            *rgb++ = colour.getBlue();
        }
    std::atomic_store(&networkFrame, std::shared_ptr<const juce::MemoryBlock>(std::move(frame)));
}

void OpenSamplApp::serviceNetworkRemote() {
    if (!networkRemoteWorker.joinable()) {
        if (!legacyRemoteUnavailable() || !remoteMode.load()) return;
        startNetworkRemote();
    }
    std::deque<NetworkInput> pending;
    {
        std::lock_guard<std::mutex> lock(networkRemoteLock);
        pending.swap(networkInputs);
    }
    if (remoteMode.load() != 2) {
        if (networkHeld) remotePointerRelease();
        networkHeld = false;
        return;
    }
    const auto now = Clock::now();
    if (networkHeld && now >= networkInputDeadline) {
        remotePointerRelease();
        networkHeld = false;
    }
    for (const auto& event : pending) {
        if (remoteMode.load() != 2) break;
        if (event.action == 'd') {
            remotePointerPress(event.x, event.y, 0);
            networkHeld = true;
            networkInputDeadline = now + std::chrono::seconds(2);
        } else if (event.action == 'u') {
            remotePointerRelease();
            networkHeld = false;
        } else if (event.action == 'm' && networkHeld) {
            remotePointerMove(event.x, event.y, 0);
            networkInputDeadline = now + std::chrono::seconds(2);
        } else {
            SurfaceButton button;
            switch (event.action) {
                case '1': button = SurfaceButton::TopLeft; break;
                case '2': button = SurfaceButton::TopMiddle; break;
                case '3': button = SurfaceButton::TopRight; break;
                case 'e': button = SurfaceButton::WheelPush; break;
                case 'p': button = SurfaceButton::Play; break;
                case 's': button = SurfaceButton::Stop; break;
                case 'b': case 'n':
                    remoteControl(SurfaceControl::Wheel, event.action == 'n' ? 1 : 127, 0);
                    continue;
                default: continue;
            }
            remoteButton(unsigned(button), true);
            remoteButton(unsigned(button), false);
        }
    }
}

void OpenSamplApp::runNetworkRemote() {
    while (!networkRemoteStop.load()) {
        if (!remoteMode.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }
        const int listener = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        sockaddr_in endpoint {};
        endpoint.sin_family = AF_INET;
        endpoint.sin_port = htons(port);
        inet_pton(AF_INET, address, &endpoint.sin_addr);
        const int reuse = 1;
        if (listener >= 0) setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        if (listener < 0 || bind(listener, reinterpret_cast<sockaddr*>(&endpoint), sizeof(endpoint)) ||
            listen(listener, 4)) {
            if (listener >= 0) close(listener);
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            continue;
        }
        networkRemoteListening.store(true);
        int video = -1;
        size_t bytesSent = 0;
        std::shared_ptr<const juce::MemoryBlock> currentFrame;
        Clock::time_point frameDeadline {};
        const auto closeVideo = [&] {
            if (video >= 0) close(video);
            video = -1;
            networkRemoteViewing.store(false);
            currentFrame.reset();
            bytesSent = 0;
        };
        while (!networkRemoteStop.load() && remoteMode.load()) {
            if (video >= 0) {
                if (bytesSent == 0 || bytesSent == frameBytes) {
                    const auto latest = std::atomic_load(&networkFrame);
                    if (latest && latest != currentFrame) {
                        currentFrame = latest;
                        bytesSent = 0;
                        frameDeadline = Clock::now() + std::chrono::milliseconds(200);
                    }
                }
                if (currentFrame && bytesSent < frameBytes) {
                    const auto* data = static_cast<const char*>(currentFrame->getData());
                    const auto sent = send(video, data + bytesSent, frameBytes - bytesSent,
                                           MSG_NOSIGNAL | MSG_DONTWAIT);
                    if (sent > 0) bytesSent += size_t(sent);
                    else if (!sent || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR))
                        closeVideo();
                    if (video >= 0 && bytesSent < frameBytes && Clock::now() >= frameDeadline)
                        closeVideo();
                }
            }
            pollfd waiting {listener, POLLIN, 0};
            if (poll(&waiting, 1, video < 0 ? 100 : 5) <= 0) continue;
            const int client = accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
            if (client < 0) continue;
            const timeval timeout {0, 200000};
            setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
            setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
            std::array<char, 4096> storage {};
            size_t used = 0;
            std::string_view request;
            const auto deadline = Clock::now() + std::chrono::milliseconds(200);
            while (used < storage.size() && Clock::now() < deadline) {
                const auto length = recv(client, storage.data() + used, storage.size() - used, 0);
                if (length <= 0) break;
                used += size_t(length);
                request = {storage.data(), used};
                if (request.find("\r\n\r\n") != std::string_view::npos) break;
            }
            const auto line = request.substr(0, request.find("\r\n"));
            if (request.find("\r\n\r\n") == std::string_view::npos || header(request, "Host") != host || !remoteMode.load())
                reply(client, "403 Forbidden", "text/plain");
            else if (line == "GET / HTTP/1.1")
                reply(client, "200 OK", "text/html; charset=utf-8", viewer.data(), viewer.size());
            else if (line == "GET /stream HTTP/1.1") {
                closeVideo();
                constexpr std::string_view response =
                    "HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\n"
                    "Cross-Origin-Resource-Policy: same-origin\r\nX-Content-Type-Options: nosniff\r\n"
                    "Content-Type: application/octet-stream\r\n\r\n";
                const int sendBuffer = 96 * 1024;
                setsockopt(client, SOL_SOCKET, SO_SNDBUF, &sendBuffer, sizeof(sendBuffer));
                setsockopt(client, IPPROTO_TCP, TCP_NODELAY, &reuse, sizeof(reuse));
                if (sendBytes(client, response.data(), response.size())) {
                    video = client;
                    networkRemoteViewing.store(true);
                    continue;
                }
            } else if (line.substr(0, 12) == "POST /input/") {
                const auto route = std::string(line.substr(12));
                NetworkInput input {};
                int consumed = 0;
                if (remoteMode.load() != 2 || header(request, "Origin") != origin)
                    reply(client, "403 Forbidden", "text/plain");
                else if (std::sscanf(route.c_str(), "%c/%3d/%3d HTTP/1.1%n", &input.action,
                                     &input.x, &input.y, &consumed) != 3 || size_t(consumed) != route.size() ||
                         std::string_view("dmu123epsbn").find(input.action) == std::string_view::npos ||
                         input.x < 0 || input.x >= 320 || input.y < 0 || input.y >= 240)
                    reply(client, "400 Bad Request", "text/plain");
                else {
                    bool accepted = false;
                    {
                        std::lock_guard<std::mutex> lock(networkRemoteLock);
                        if (networkInputs.size() < 32) {
                            networkInputs.push_back(input);
                            accepted = true;
                        }
                    }
                    reply(client, accepted ? "204 No Content" : "429 Too Many Requests", "text/plain");
                }
            } else reply(client, "404 Not Found", "text/plain");
            close(client);
        }
        closeVideo();
        close(listener);
        networkRemoteListening.store(false);
        std::atomic_store(&networkFrame, std::shared_ptr<const juce::MemoryBlock>{});
    }
}
