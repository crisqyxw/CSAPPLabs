/*
 * tsh - A tiny shell program with job control
 *
 * <Put your name and login ID here>
 */
#include <assert.h>
#include <bits/types/sigset_t.h>
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

// 常量
#define MAXLINE 1024   // 最多允许行数
#define MAXARGS 128    // 一条命令最多允许参数数
#define MAXJOBS 16     // 同时允许进行的最多数任务
#define MAXJID 1 << 16 // 最大的Job ID

// 任务状态
#define UNDEF 0 // 未定义
#define FG 1    // 前台
#define BG 2    // 后台
#define ST 3    // 已停止

/*
 * 状态转换：
 * FG -> ST: Ctrl+Z
 * ST -> FG: fg 命令
 * ST -> BG: bg 命令
 * BG -> FG: fg 命令
 * （fg同时负责启动新fg命令和将bg命令提升为fg命令）
 * */

// 全局变量
sigset_t global_msk;     // 全局信号掩码
extern char **environ;   // libc中定义
char prompt[] = "tsh> "; // 命令行Prompt
int verbose = 0;         // 是否打印详细输出
int nextjid = 1;         // 将申请的下一个JID
char sbuf[MAXLINE];      // 用于组合sprintf结果

// 要完成的函数
void eval(char *cmdline);
int builtin_cmd(char **argv);
void do_bgfg(char **argv);
void waitfg(pid_t pid);

void sigchld_handler(int sig);
void sigtstp_handler(int sig);
void sigint_handler(int sig);

// 一个任务
struct job_t {
  pid_t pid;             // Job的PID
  int jid;               // Job的JID
  int state;             // Job状态
  char cmdline[MAXLINE]; // 启动Job的命令行
};
struct job_t jobs[MAXJOBS]; // Job列表

int parseline(const char *cmdline, char **argv);

void sigquit_handler(int sig);

void clearjob(struct job_t *job);
void initjobs(struct job_t *jobs);
int maxjid(struct job_t *jobs);
int addjob(struct job_t *jobs, pid_t pid, int state, char *cmdline);
int deletejob(struct job_t *jobs, pid_t pid);
pid_t fgpid(struct job_t *jobs);
struct job_t *getjobpid(struct job_t *jobs, pid_t pid);
struct job_t *getjobjid(struct job_t *jobs, int jid);
int pid2jid(pid_t pid);
void listjobs(struct job_t *jobs);

void usage(void);
void unix_error(char *msg);
void app_error(char *msg);
typedef void handler_t(int);
handler_t *Signal(int signum, handler_t *handler);

// Shell 的主循环
int main(int argc, char **argv) {
  char c;
  char cmdline[MAXLINE];
  int emit_prompt = 1; // 是否显示command prompt

  // 将stderr输出重定向到stdout
  dup2(1, 2);

  // 解析shell启动参数（e.g.: -h、-vp、-hv等，可组合）
  while ((c = getopt(argc, argv, "hvp")) != EOF) {
    switch (c) {
    case 'h': // 显示帮助信息
      usage();
      break;
    case 'v': // 启动详细输出
      verbose = 1;
      break;
    case 'p':          // 无Prompt启动
      emit_prompt = 0; // 设置每次重绘时不打印prompt
      break;
    default:
      // 传入无效参数时打印帮助信息
      usage();
    }
  }

  // 安装 Signal Handler
  Signal(SIGINT, sigint_handler);   // ctrl-c
  Signal(SIGTSTP, sigtstp_handler); // ctrl-z
  Signal(SIGCHLD, sigchld_handler); // 暂停或被杀的子任务
  // Stop: 暂停，不运行但保留在内存中，可重启（恢复）
  // Terminate: 停止，消除一切存在，重启只能起一个新进程

  // 一种优雅的停止Shell的方法
  Signal(SIGQUIT, sigquit_handler);

  // 初始化全局mask
  // 内核维护进程级别的信号敏感表，进程对mask掉的信号不敏感，不接收信号。这里设置为全部敏感，防止阻塞
  sigemptyset(&global_msk); // 任何信号都能触发

  // 初始化任务列表
  initjobs(jobs);

  // 启动Shell的REPL
  while (1) {
    // 打印prompt
    if (emit_prompt) {
      printf("%s", prompt);
      fflush(stdout);
    }

    // 没有获取到命令
    if ((fgets(cmdline, MAXLINE, stdin) == NULL) && ferror(stdin))
      app_error("fgets error");
    if (feof(stdin)) { // Ctrl+D
      fflush(stdout);
      exit(0);
    }

    // 解析cmdline
    eval(cmdline);
    fflush(stdout);
    fflush(stdout);
  }

  exit(0); // Fallback语句
}

/* 解析一行输入，返回该任务是否为后台输入
 * 解析argv时需要通过“while argv[arg] != NULL”进行遍历
 * */
int parseline(const char *cmdline, char **argv) {
  static char array[MAXLINE]; // 命令行的一份拷贝
  char *buf = array;          // 命令行遍历指针
  char *delim;                // 标记了“目前正在解析的参数的结束位点”
  int argc;                   // 参数数量（argument count）
  int backgrounded;           // 是否为后台任务

  // 拷贝cmdline
  strcpy(buf, cmdline);
  // 将getline留下的换行符变为space，方便解析
  buf[strlen(buf) - 1] = ' '; /* replace trailing '\n' with space */

  // 消费前缀space，相当于trim();
  while (*buf && (*buf == ' ')) {
    buf++;
  }

  // 构建argv列表
  argc = 0;

  // 为了在接下来不要误匹配
  // e.g.: echo 'hello world' 的第一个参数不是 'hello
  if (*buf == '\'') {
    buf++;
    // 去除前导单引号，自然匹配到闭合单引号
    delim = strchr(buf, '\'');
  } else {
    delim = strchr(buf, ' ');
  }

  // delim是否非空
  while (delim) {
    argv[argc++] = buf;
    *delim = '\0'; // 因为参数列表需要一个完整的串
    buf = delim + 1;

    // 吃掉后继空格
    while (*buf && (*buf == ' '))
      buf++;

    // 初始化下一个参数的delim
    if (*buf == '\'') {
      buf++;
      delim = strchr(buf, '\'');
    } else {
      delim = strchr(buf, ' ');
    }
  }
  // 有效arg位为 [0, argc-1]，所以argv[argc]是永远不可能用到的
  argv[argc] = NULL;

  // 忽略空行
  if (argc == 0) {
    return 1;
  }

  // 最后一个参数是"&"时启动后台任务
  if ((backgrounded = (*argv[argc - 1] == '&')) != 0) {
    // 该参数已消费
    argv[--argc] = NULL;
  }

  // 返回是否为后台任务
  return backgrounded;
}

// 任务管理相关helper函数

// 重置任务
// 将jid、pid、state、cmdline全部设置为未使用状态，对应Terminate
void clearjob(struct job_t *job) {
  job->pid = 0;
  job->jid = 0;
  job->state = UNDEF;
  job->cmdline[0] = '\0';
}

// 初始化任务列表
void initjobs(struct job_t *jobs) {
  int i;

  for (i = 0; i < MAXJOBS; i++)
    clearjob(&jobs[i]);
}

// 返回目前已分配的最大JID
int maxjid(struct job_t *jobs) {
  int max = 0;

  // 依靠jid确定当前job是否分配了
  for (int current_job = 0; current_job < MAXJOBS; current_job++)
    if (jobs[current_job].jid > max)
      // 更新Max JID
      max = jobs[current_job].jid;
  //   返回Max JID
  return max;
}

// 在任务列表中添加任务
int addjob(struct job_t *jobs, pid_t pid, int state, char *cmdline) {
  int i;

  // 不允许PID小于 1 (Unix进程管理中，PID 0是内核的空闲Fallback进程)
  if (pid < 1) {
    return 0;
  }

  // 遍历Jubs决定插入点
  for (i = 0; i < MAXJOBS; i++) {
    // 如果发现未使用的空Job槽
    if (jobs[i].pid == 0) {
      // 放置Job
      jobs[i].pid = pid;
      jobs[i].state = state;
      // NOTE: 本项目的JID允许有缺口，添加时直接递增，删除时取当前最大JID递增
      // job的JID吗？
      jobs[i].jid = nextjid++; // nextjid始终维护目前已分配Job的JID的上界
      if (nextjid > MAXJOBS) {
        nextjid = 1;
      }

      // 更新job存储的cmdline
      strcpy(jobs[i].cmdline, cmdline);

      // 是否显示DEBUG日志
      if (verbose) {
        printf("Added job [%d] %d %s\n", jobs[i].jid, jobs[i].pid,
               jobs[i].cmdline);
      }

      // 1表示成功
      return 1;
    }
  }
  printf("Tried to create too many jobs\n");
  // 0表示失败
  return 0;
}

// 从任务列表中删除任务
int deletejob(struct job_t *jobs, pid_t pid) {
  if (pid < 1) {
    return 0;
  }

  // 遍历Job列表
  for (int i = 0; i < MAXJOBS; i++) {
    if (jobs[i].pid == pid) {
      if (verbose) {
        printf("Job with pid:%d deleted\n", jobs[i].pid);
      }
      clearjob(&jobs[i]);
      // 这里真的不重用原有的JID啊？
      nextjid = maxjid(jobs) + 1;
      // 成功删除
      return 1;
    }
  }
  // 未能删除任务
  return 0;
}

// 获取当前前台任务的PID
pid_t fgpid(struct job_t *jobs) {
  // 遍历检索前台PID
  for (int i = 0; i < MAXJOBS; i++) {
    if (jobs[i].state == FG) {
      // 检索成功
      return jobs[i].pid;
    }
  }

  // 检索失败
  return 0;
}

// 通过PID定位任务，未找到则返回空指针
struct job_t *getjobpid(struct job_t *jobs, pid_t pid) {
  if (pid < 1) {
    // 不合法的PID
    return NULL;
  }

  // 遍历定位所需Job
  for (int i = 0; i < MAXJOBS; i++) {
    if (jobs[i].pid == pid) {
      // 找到任务
      return &jobs[i];
    }
  }

  // Fallback: 返回空指针
  return NULL;
}

// 通过JID定位任务，未找到则返回空指针
struct job_t *getjobjid(struct job_t *jobs, int jid) {
  if (jid < 1) {
    return NULL;
  }
  for (int i = 0; i < MAXJOBS; i++) {
    if (jobs[i].jid == jid) {
      return &jobs[i];
    }
  }
  // 查找失败，Fallback
  return NULL;
}

// 转换PID为JID，未找到则返回0
int pid2jid(pid_t pid) {
  if (pid < 1) {
    return 0;
  }
  for (int i = 0; i < MAXJOBS; i++) {
    if (jobs[i].pid == pid) {
      return jobs[i].jid;
    }
  }
  return 0;
}

// 打印任务列表
void listjobs(struct job_t *jobs) {
  for (int i = 0; i < MAXJOBS; i++) {
    if (jobs[i].pid != 0) {
      printf("[%d] (%d) ", jobs[i].jid, jobs[i].pid);
      switch (jobs[i].state) {
      case BG:
        printf("Running ");
        break;
      case FG:
        printf("Foreground ");
        break;
      case ST:
        printf("Stopped ");
        break;
      default:
        printf("listjobs: Internal error: job[%d].state=%d ", i, jobs[i].state);
      }
      printf("%s", jobs[i].cmdline);
    }
  }
}

// 其他 helper 函数

// 打印用法
void usage(void) {
  printf("Usage: shell [-hvp]\n");
  printf("   -h   print this message\n");
  printf("   -v   print additional diagnostic information\n");
  printf("   -p   do not emit a command prompt\n");
  exit(1);
}

// 包装Unix标准error
void unix_error(char *msg) {
  fprintf(stdout, "%s: %s\n", msg, strerror(errno));
  exit(1);
}

// 包装应用程序error
void app_error(char *msg) {
  fprintf(stdout, "%s\n", msg);
  exit(1);
}

// 安装系统信号
handler_t *Signal(int signum, handler_t *handler) {
  struct sigaction action, old_action;

  action.sa_handler = handler;
  sigemptyset(&action.sa_mask); /* block sigs of type being handled */
  action.sa_flags = SA_RESTART; /* restart syscalls if possible */

  if (sigaction(signum, &action, &old_action) < 0)
    unix_error("Signal error");
  return (old_action.sa_handler);
}

// 举止优雅地退出~
void sigquit_handler(int sig) {
  printf("Terminating after receipt of SIGQUIT signal\n");
  exit(1);
}

// 下面就该是我的实现了

/*
 * eval - Evaluate the command line that the user has just typed in
 *
 * If the user has requested a built-in command (quit, jobs, bg or fg)
 * then execute it immediately. Otherwise, fork a child process and
 * run the job in the context of the child. If the job is running in
 * the foreground, wait for it to terminate and then return.  Note:
 * each child process must have a unique process group ID so that our
 * background children don't receive SIGINT (SIGTSTP) from the kernel
 * when we type ctrl-c (ctrl-z) at the keyboard.
 */
/* eval - 解析用户输入的cmdline
 * 当用户输入的命令匹配到内建的命令时，立刻运行，否则fork一个子进程并让任务运行在子进程中
 * 当Job运行在Forecround模式，等待它返回（采用轮询？）
 * NOTE: 每个子进程必须有一个独立的process group
 * ID，否则我们的后台子进程不会因为我们输入Ctrl+C/ Ctrl+Z 被杀
 *
 * 后台任务的语意就是：Shell退出后任务不结束
 * 内建任务：
 * - quit: 退出 shell
 * - jobs: 打印job列表
 * - bg: 将当前foreground任务转为background任务
 * - fg: 将当前background任务转为foreground任务
 */

// 前置知识：
// 1. fork():
// 创建一个与自己完全相同的进程，其在父进程返回子进程的PID，在子进程返回 0
//
// 2. exec():
// 使用给定命令替换自己
//
// 3. getpgrp():
// 获得当前进程组的信息
//
// 4. setpgid(pid_t pid, pid_t pgid):
// 设置自己或子进程的PGID，即进程组ID
// 注：一个进程在其子进程已经执行exec()之后就无法修改该子进程的进程组ID
//
// 5. getpid(): 返回自己的PID
//
// 6. getppid(): 返回父进程PID

void eval(char *cmdline) {
  char *argv[MAXARGS]; // 声明argv列表
                       // 是否创建后台进程
  int backgrounded = parseline(cmdline, argv);
  if (!builtin_cmd(argv)) {
    pid_t child_pid = fork(); // 创建新进程
    if (child_pid == 0) {
      // 子进程逻辑
      // 这里需要设置PGID != parent.PGID
      int my_pid = getpid();
      // 合法的PGID是子进程自己的PID或父进的PID
      setpgid(my_pid, my_pid);

      // 首个argv是程序名称
      if (execvp(argv[0], argv) == -1) {
        // exec 失败
        fprintf(stderr, "%s: Command not found\n", argv[0]);
        _exit(1); // 失败返回
      }
    } else if (child_pid == -1) {
      // 创建子进程失败
      app_error("failed to create subprocess");
    } else {
      // 解析命令
      // 添加Job
      if (backgrounded) {
        addjob(jobs, child_pid, BG, cmdline);
        printf("[%d] (%d) %s", pid2jid(child_pid), child_pid, cmdline);
      } else {
        addjob(jobs, child_pid, FG, cmdline);
        // TODO: 等待前台进程退出
        waitfg(child_pid);
      }
    }
  }
}

/*
 * builtin_cmd: 匹配并使用内建命令
 * */
int builtin_cmd(char **argv) {
  char *buildins[4] = {
      "quit",
      "jobs",
      "fg",
      "bg",
  };

  for (int i = 0; i < 4; i++) {
    if (strcmp(argv[0], buildins[i]) == 0) {
      if (verbose) {
        printf("%s matched\n", argv[0]);
      }
      switch (i) {
      case 0: {
        // quit
        exit(0);
        break;
      }
      case 1: {
        // jobs
        listjobs(jobs);
        break;
      }
      case 2:
      case 3: {
        do_bgfg(argv);
        break;
      }
      default: {
        // 这里应该是不可能到达的
        break;
      }
      }
      return 1;
    }
  }
  return 0; /* not a builtin command */
}

// 处理 bg 和 fg 命令
void do_bgfg(char **argv) {
  if (argv[1] == NULL) {
    printf("%s command requires PID or %%jobid argument\n", argv[0]);
    return;
  }
  struct job_t *job = NULL;
  if (argv[1][0] == '%') {
    // 这应该是一个Job ID
    job = getjobjid(jobs, atoi((argv[1]) + 1));
    if (job == NULL) {
      printf("%s: No such job\n", argv[1]);
      return;
    }
  } else if (isdigit(argv[1][0])) {
    // Process ID查询
    job = getjobpid(jobs, atoi(argv[1]));
    if (job == NULL) {
      printf("(%s): No such process\n", argv[1]);
      return;
    }
  } else {
    printf("%s: argument must be a PID or %%jobid\n", argv[0]);
    return;
  }

  int fore = 0;
  // 开始处理fg/bg逻辑
  if (strcmp(argv[0], "fg") == 0) {
    fore = 1;
  }
  // 这是要把某个job提到前台
  switch (job->state) {
  case FG:
  case UNDEF: {
    return;
  }
  case BG: {
    // 提升到fg
    if (fore) {
      job->state = FG;
      waitfg(job->pid);
    }
    break;
  }
  case ST: {
    // 已停止的进程，需要发送SIGCONT到整个进程组
    kill(-job->pid, SIGCONT);
    if (fore) {
      job->state = FG;
      waitfg(job->pid);
    } else {
      job->state = BG;
      printf("[%d] (%d) %s", job->jid, job->pid, job->cmdline);
    }
    break;
  }
  }
}

// 直到foreground command返回前一直等待
void waitfg(pid_t pid) {
  while (fgpid(jobs) != 0) {
    // 还有前台任务
    sigsuspend(&global_msk);
  }
}

/*
 * SIGCHLD 处理器
 * 系统在子进程结束或接收到SIGSTOP/SIGTSTP信号时向该handler发送
 * */
void sigchld_handler(int sig) {
  // 遍历jobs更新
  int status = 0;
  int pid = waitpid(-1, &status, WNOHANG | WUNTRACED);
  while (pid > 0) {

    // 正常运行结束退出
    if (WIFEXITED(status)) {
      deletejob(jobs, pid); // 删除对应的job

      // 被SIGTSTP了
    } else if (WIFSTOPPED(status)) {
      // 子进程被停止，没有退出
      printf("Job [%d] (%d) stopped by signal %d\n", pid2jid(pid), pid,
             WSTOPSIG(status));
      getjobpid(jobs, pid)->state = ST;

      // 被SIGINT了
    } else if (WIFSIGNALED(status)) {
      printf("Job [%d] (%d) terminated by signal %d\n", pid2jid(pid), pid,
             WTERMSIG(status));
      deletejob(jobs, pid); // 删除对应的job
    }
    // 找到的进程就是退出的子进程
    pid = waitpid(-1, &status, WNOHANG | WUNTRACED); // 下一个退出的子进程
  }
  if (verbose) {
    printf("All stopped jobs recycled\n");
  }
}

/*
 * SIGINT 处理器，当用户Ctrl+C等操作时会触发该处理器
 * 将该信号转发到当前的前台应用
 */
void sigint_handler(int sig) {
  if (verbose) {
    printf("SIGINT received\n");
  }
  for (int job = 0; job < MAXJOBS; job++) {
    if (jobs[job].state == FG) {
      kill(-jobs[job].pid, SIGINT);
      break;
    }
  }
}

void sigtstp_handler(int sig) {
  if (verbose) {
    printf("SIGTSTP received\n");
  }
  for (int job = 0; job < MAXJOBS; job++) {
    if (jobs[job].state == FG) {
      kill(-jobs[job].pid, SIGTSTP);
      break;
    }
  }
}
