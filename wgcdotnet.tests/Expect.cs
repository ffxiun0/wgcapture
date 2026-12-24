using System;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace wgcdotnet.tests
{
    internal static class Expect
    {
        /// <summary>action がちょうど T 型の例外 (派生型は不可) を投げることを確認し、その例外を返す</summary>
        public static T Throws<T>(Action action) where T : Exception
        {
            try
            {
                action();
            }
            catch (Exception e)
            {
                Assert.AreEqual(typeof(T), e.GetType(), e.ToString());
                return (T)e;
            }
            throw new AssertFailedException($"{typeof(T).Name} が発生しない");
        }
    }
}
