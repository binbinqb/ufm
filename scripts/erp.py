#!/usr/bin/python3
#auto upload target file to erp
#miaofng@2021-10-08 initial version
#

import os, sys, json, time
import paramiko

user   = 'ec2-user'
id_rsa = "/mnt/d/install/licenses/aws-key/.ssh/ulicar-aws/id_rsa"
php = "/var/www/html/erp/file_admin.php"
dst = "/var/www/html/tmp"
cmd = "php"

if 0:
	user   = "miaofng"
	dst    = "/home/miaofng"
	id_rsa = "/mnt/d/install/licenses/key-aliyun/aliyun_miaofng_id_rsa"
	php    = "/mnt/data/nginx/html/erp/file_admin.php"
	cmd    = "/usr/local/php/bin/php"

if 1:
	user   = "root"
	dst    = "/root"
	id_rsa = "/mnt/d/install/key-erp/keypair-root.pem"
	php    = "/mnt/data/nginx/html/erp/file_admin.php"
	cmd    = "/usr/local/php/bin/php"

class Erp:
	server = "www.ulicar.com"

	def __init__(self):
		print("login to %s:22 ..." % self.server)
		private_key = paramiko.RSAKey.from_private_key_file(id_rsa)
		self._ssh = ssh = paramiko.SSHClient()
		ssh.set_missing_host_key_policy(paramiko.AutoAddPolicy())
		ssh.connect(hostname=self.server,port=22,username=user,pkey=private_key)

		self._transport = transport = paramiko.Transport((self.server, 22))
		transport.connect(username=user, pkey=private_key)
		self._sftp = sftp = paramiko.SFTPClient.from_transport(transport)

	def run(self, cmdline):
		print(">>> %s" % cmdline);
		stdin, stdout, stderr = self._ssh.exec_command(cmdline)
		result = stdout.read()
		if not result: result = stderr.read()
		if not isinstance(result, str): result = result.decode("utf8")
		print("<<<\n%s" % result)
		return result

	def upload(self, src, dst):
		self._sftp.put(src, dst)

	def dnload(self, src, dst):
		self._sftp.get(src, dst)

	def close(self):
		self._ssh.close()
		self._transport.close()

if __name__ == '__main__':
	from git import Repo
	script = os.path.abspath(__file__)
	script_dir = os.path.dirname(script)
	dir_git = os.path.join(script_dir, "../.git")

	repo = Repo(dir_git)
	#print(repo.git.log('-2'))
	#print(repo.git.log('-1', '--pretty=format:%H %s'))
	#print(repo.git.log('-1', '--pretty=format:%s'))

	usage = """
	erp.py xxx.bin CONFIG_BOARD_ERP [remark]
	"""

	if len(sys.argv) < 3:
		print(usage)
		sys.exit(0)

	src = sys.argv[1]
	cid = sys.argv[2]
	remark = repo.git.log('-1', '--pretty=format:%s')
	if len(sys.argv) > 3: remark = sys.argv[3]

	ver = repo.git.log('-1', '--pretty=format:%h')
	"""
	if "@" in fname:
		prefix, suffix = fname.split('@')
		fname = "%s_%s@%s" % (prefix, ver, suffix)
	"""
	src_name = os.path.basename(src)
	base, ext = os.path.splitext(src_name)
	dst_name = "%s_%s%s" % (base, ver, ext)

	#local copy
	import shutil
	shutil.copyfile(src, src.replace(src_name, dst_name))

	#upload to remote
	dst_path = os.path.join(dst, dst_name)
	erp = Erp()
	erp.upload(src, dst_path)

	para = {
		"file"  : dst_path,
		"cid"   : cid,
		"remark": remark.replace("'", '"'),
	}

	cmdline = "%s -f %s '%s'" % (cmd, php, json.dumps(para))
	erp.run(cmdline)
	#erp.run("ls %s" % dst)
