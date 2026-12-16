# Homebrew formula for RoLang (builds from the tagged source tarball).
# Submit to homebrew-core, or use directly:
#   brew install --formula packaging/homebrew/rolang.rb
class Rolang < Formula
  desc "Tiny programming language built in C, mixing C, Rust and Go syntax"
  homepage "https://github.com/Rolang-Programmimg/rolang"
  url "https://github.com/Rolang-Programmimg/rolang/archive/refs/tags/v1.12.0.tar.gz"
  # Regenerate after tagging: shasum -a 256 of the v1.7.0 source tarball.
  sha256 "815030e5f4956aaa76b20097887406febff510d3b1c84f6fbc5e8e951dff0512"
  license "MIT"

  depends_on "pkg-config" => :build
  depends_on "pcre2"

  def install
    system "make", "install", "PREFIX=#{prefix}", "CFLAGS=-std=c11 -O2 -Wall -Wextra -g -I#{Formula["pcre2"].opt_include}"
  end

  test do
    (testpath/"hello.ro").write <<~EOS
      rolang::import::<quickprt>

      stack->main() {
          prt_("Hello, {}!", "world");
        }
      }
    EOS
    assert_match "Hello, world!", shell_output("#{bin}/rolang run #{testpath}/hello.ro")
  end
end
