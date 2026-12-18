1, 配置IP地址
用文本编辑器打开文件 dhcpcd.conf， 翻到结尾
interface eth0
static ip_address=10.20.46.1/23  <-----修改这里(10.20.x.x/23, x为可修改项)
static routers=10.20.47.250
static domain_name_servers=10.20.47.250

2, 配置分站ID
用文本编辑器打开hpsub(注：无扩展名)，开头处
#echo $@ > /boot/hpsub/hpsub.log

sid=1  <-----  修改这里，建议跟IP地址最后一段保持一致

case "$1" in
    start)

3，配置传感器开/关
用文本编辑器NOTEPAD++打开 sensor.py, 文件开头处
#########################configs###########################
# "smog", "o2", "co2", "ch4", "h2o", "co"
sensors_list = [
#	"smog",  <----- 去掉前面的#则使能该传感器
#	"o2",
	"co2",
	"ch4",
#	"h2o",
#	"co"
]

