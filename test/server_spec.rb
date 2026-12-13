require 'socket'
require 'tmpdir'

describe 'server' do
  around do |example|
    Dir.mktmpdir do |dir|
      @dir = dir
      example.run
    end
  end

  def free_port
    server = TCPServer.new('127.0.0.1', 0)
    port = server.addr[1]
    server.close
    port
  end

  def connect(port)
    deadline = Time.now + 5
    begin
      TCPSocket.new('127.0.0.1', port)
    rescue Errno::ECONNREFUSED
      raise if Time.now > deadline
      sleep 0.05
      retry
    end
  end

  def wait_for(log, text)
    deadline = Time.now + 5
    until File.read(log).include?(text)
      raise "timeout waiting for #{text.inspect}" if Time.now > deadline
      sleep 0.05
    end
  end

  def stop(pid)
    Process.kill('INT', pid)
    Process.wait2(pid)[1]
  rescue Errno::ESRCH, Errno::ECHILD
    nil
  end

  it 'receives bytes from a client, logs them in hex and stops on SIGINT' do
    port = free_port
    log = File.join(@dir, 'server.log')
    pid = Process.spawn('./db', '--serve', port.to_s, File.join(@dir, 'test.db'),
                        err: log, out: File::NULL)
    status = nil
    begin
      socket = connect(port)
      socket.write([8, 80877103].pack('N2'))
      socket.close
      wait_for(log, 'client disconnected')
    ensure
      status = stop(pid)
    end

    expect(File.read(log)).to include('00 00 00 08 04 d2 16 2f')
    expect(status.exitstatus).to eq(0)
  end

  it 'accepts a new client after the previous one disconnects' do
    port = free_port
    log = File.join(@dir, 'server.log')
    pid = Process.spawn('./db', '--serve', port.to_s, File.join(@dir, 'test.db'),
                        err: log, out: File::NULL)
    begin
      connect(port).close
      wait_for(log, 'client disconnected')
      second = connect(port)
      second.write('hello')
      second.close
      wait_for(log, '68 65 6c 6c 6f')
    ensure
      stop(pid)
    end

    expect(File.read(log).scan('client connected').size).to eq(2)
  end

  it 'rejects an invalid port' do
    output = IO.popen(['./db', '--serve', 'abc', File.join(@dir, 'test.db')], &:read)
    expect(output).to eq("Invalid port: 'abc'.\n")
  end
end
