#!/usr/bin/python
#This file is used by bldc project to modify iar project file(*.ewp) according to the 'make xconfig' result
#miaofng@2010 initial version
#

import os, sys
from lxml import etree
import bio

#the same path viewed by different app
top_dir = os.getcwd()
dir_prefix = "$PROJ_DIR$/.."

def path_win(path):
	ret = "";
	size = len(path)
	for i in range(size):
		if (path[i] != '/'):
			ret = ret + path[i];
		else:
			ret = ret + '\\';
	return ret;

def uv5_set(uv5, value, xpath):
	root = uv5.getroot()

	tag = None
	if "@" in os.path.basename(xpath):
		xpath, tag = os.path.split(xpath)
		tag = tag.strip("@")

	#find chip select option
	node_list = root.xpath(xpath)
	if not node_list: print("\033[1;31m!!!uv5_set error: not found ... %s\033[0m" % xpath)
	for node in node_list:
		print("uv5_set: '%s = %s'" % (xpath, value))
		if tag is None: node.text = value.replace('"', '')
		else: node.attrib[tag] = value.replace('"', '')

def uv5_get(uv5, xpath):
	root = uv5.getroot()
	#find chip select option
	node_list = root.xpath(xpath)
	if not node_list:
		print("\033[1;31m!!!uv5_set error: not found ... %s\033[0m" % xpath)
		return None

	value = ""
	for node in node_list:
		if node.text: value = node.text
		print(value.replace("\\", "/"))
		break

	return value

#iar inc test.ewp src/include/
def uv5_inc(uv5, folder):
	xpath = "//VariousControls/IncludePath"
	includes = uv5_get(uv5, xpath)
	includes = includes.split(";")
	includes.append(os.path.join("../", folder))
	includes = list(filter(lambda m: m.strip(), includes))
	includes = ";".join(includes)
	includes = includes.replace("/", "\\")
	if 1:
		i = 0
		for inc in includes.split(";"):
			print("include #%02d: %s" % (i, inc))
			i += 1
	uv5_set(uv5, includes, xpath)

def uv5_def(uv5, macro):
	xpath = "//VariousControls/Define"
	separator = ","
	macros = uv5_get(uv5, xpath)
	macros = macros.split(separator)
	macros.append(macro)
	macros = list(filter(lambda m: m.strip(), macros))
	macros = separator.join(macros)
	uv5_set(uv5, macros, xpath)

#iar ldf test.ewp --image_file $PROJ_DIR$\oid_ps.bmp.bin,image_main_window,.text,4
def uv5_ldf(iar, *option):
	pass

#iar add test.ewp src/lib iar/ motor/ shell/ sys/ ...
def uv5_add(uv5, folder, *childs):
	"""
	<Group>
	  <GroupName>User</GroupName>
	  <Files>
		<File>
		  <FileName>TCP_Server.c</FileName>
		  <FileType>1</FileType>
		  <FilePath>.\TCP_Server.c</FilePath>
		</File>
	  </Files>
	</Group>
	"""
	root = uv5.getroot()
	node_list = root.xpath("//Target/Groups")
	if node_list: groups = node_list[0]
	else:
		target = root.xpath("//Target")[0]
		groups = etree.SubElement(target, "Groups")

	#create a new group
	group = etree.SubElement(groups, "Group")
	etree.SubElement(group, "GroupName").text = folder
	files = etree.SubElement(group, "Files")

	uv5_file_type_list = {
		".c" : 1,
		".s" : 2,
		".lib" : 4,
	}

	#add file to group/files
	has_obj = False
	for child in childs:
		src_path = None
		if bio.lib_check(child):
			src_path = os.path.join(folder, child)

		if bio.obj_check(child):
			obj_path = os.path.join(folder, child)
			src_path = bio.src_search(obj_path)
			if src_path is None:
				src_path = obj_path

		if src_path:
			print("group %s += %s" % (folder, src_path))
			# Keil preprocesses uppercase .S only. Windows lookup can return .s for both.
			if src_path.endswith(".s"):
				assembly = os.path.basename(src_path)[:-2] + ".S"
				if assembly in os.listdir(os.path.dirname(src_path) or "."):
					src_path = src_path[:-2] + ".S"
			src_name = os.path.basename(src_path)
			_, ext = os.path.splitext(src_path)
			file = etree.SubElement(files, "File")
			etree.SubElement(file, "FileName").text = src_name
			etree.SubElement(file, "FileType").text = str(uv5_file_type_list[ext.lower()])
			etree.SubElement(file, "FilePath").text = os.path.join("..", src_path)
			has_obj = True

	#empty group, remove it
	if not has_obj:
		groups.remove(group)

def uv5_clr(uv5):
	root = uv5.getroot()

	#remove files
	node_list = root.xpath("//Target/Groups")
	if node_list:
		groups = node_list[0]
		node_list = groups.xpath("Group")
		for group in node_list:
			group_name = group.xpath("GroupName")[0].text
			print("uv5_clr: removing group ... '%s'" % group_name)
			groups.remove(group)

	#remove includes
	xpath = "//VariousControls/IncludePath"
	uv5_set(uv5, "", xpath)

	#remove def macros
	xpath = "//VariousControls/Define"
	uv5_set(uv5, "", xpath)

cmd_list = {
	"clr" : uv5_clr,
	"set" : uv5_set,
	"get" : uv5_get,
	"add" : uv5_add,
	"inc" : uv5_inc,
	"def" : uv5_def,
	"ldf" : uv5_ldf,
}

if __name__ == '__main__':
	fpath = "./Project.uvprojx"
	parser = etree.XMLParser(remove_blank_text=True)
	xml = etree.parse(fpath, parser)
	uv5_clr(xml)
	uv5_set(xml, "ulp8", "//Target/TargetName")
	uv5_get(xml, "//VariousControls/IncludePath")
	uv5_get(xml, "//VariousControls/Define")
	uv5_add(xml, "../src/drivers/", "adc/", "uart/", "time_stm8l.o", "console.o")
	xml.write(fpath, pretty_print=True)
